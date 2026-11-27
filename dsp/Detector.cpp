#include "dsp/Detector.h"

#include <algorithm>
#include <cmath>

// Sidechain detector: 12 dB/oct key filter, two peak followers, envelope, onset.

namespace ratchet
{

namespace
{

constexpr double pi = 3.14159265358979323846;
constexpr double filterQ = 0.70710678118654752;
constexpr double minCutHz = 20.0;
constexpr double maxCutHz = 20000.0;
constexpr double maxCutFractionOfSampleRate = 0.45;   // keeps the biquads well below Nyquist

constexpr double fastAttackMs = 0.5;
constexpr double fastReleaseMs = 20.0;
constexpr double slowAttackMs = 20.0;
constexpr double slowReleaseMs = 200.0;

/** The envelope reaches 1 this many dB above the threshold. */
constexpr double envelopeRangeDb = 24.0;

/** One-pole smoothing coefficient for a time constant in milliseconds. */
double onePoleCoefficient (double timeMs, double sampleRate)
{
    return 1.0 - std::exp (-1.0 / (timeMs * 0.001 * sampleRate));
}

Detector::Biquad normalised (double b0, double b1, double b2, double a0, double a1, double a2)
{
    Detector::Biquad section;
    section.b0 = b0 / a0;
    section.b1 = b1 / a0;
    section.b2 = b2 / a0;
    section.a1 = a1 / a0;
    section.a2 = a2 / a0;
    return section;
}

double clampedCutHz (double cutHz, double sampleRate)
{
    return std::min (cutHz, sampleRate * maxCutFractionOfSampleRate);
}

/** Keeps the section's memory, replaces its coefficients. */
void setCoefficients (Detector::Biquad& section, const Detector::Biquad& coefficients)
{
    section.b0 = coefficients.b0;
    section.b1 = coefficients.b1;
    section.b2 = coefficients.b2;
    section.a1 = coefficients.a1;
    section.a2 = coefficients.a2;
}

Detector::Biquad highPassCoefficients (double cutHz, double sampleRate)
{
    const double w0 = 2.0 * pi * clampedCutHz (cutHz, sampleRate) / sampleRate;
    const double alpha = std::sin (w0) / (2.0 * filterQ);
    const double c = std::cos (w0);
    return normalised ((1.0 + c) / 2.0, -(1.0 + c), (1.0 + c) / 2.0, 1.0 + alpha, -2.0 * c, 1.0 - alpha);
}

Detector::Biquad lowPassCoefficients (double cutHz, double sampleRate)
{
    const double w0 = 2.0 * pi * clampedCutHz (cutHz, sampleRate) / sampleRate;
    const double alpha = std::sin (w0) / (2.0 * filterQ);
    const double c = std::cos (w0);
    return normalised ((1.0 - c) / 2.0, 1.0 - c, (1.0 - c) / 2.0, 1.0 + alpha, -2.0 * c, 1.0 - alpha);
}

double tickBiquad (Detector::Biquad& section, double input)
{
    const double output = section.b0 * input + section.z1;
    section.z1 = section.b1 * input - section.a1 * output + section.z2;
    section.z2 = section.b2 * input - section.a2 * output;
    return output;
}

/** Peak follower: fast attack when the input rises, release otherwise. */
double followPeak (double state, double input, double attack, double release)
{
    return state + (input > state ? attack : release) * (input - state);
}

bool sameSettings (const DetectorSettings& a, const DetectorSettings& b)
{
    return a.thresholdDb == b.thresholdDb && a.sensitivity == b.sensitivity && a.holdoffMs == b.holdoffMs
        && a.lowCutHz == b.lowCutHz && a.highCutHz == b.highCutHz;
}

} // namespace

void resetDetector (Detector& detector)
{
    detector.lowCut.z1 = detector.lowCut.z2 = 0.0;
    detector.highCut.z1 = detector.highCut.z2 = 0.0;
    detector.fast = 0.0;
    detector.slow = 0.0;
    detector.armed = true;
    detector.holdoffRemaining = 0;
}

void prepareDetector (Detector& detector, double sampleRate)
{
    detector.sampleRate = sampleRate;
    detector.fastAttack = onePoleCoefficient (fastAttackMs, sampleRate);
    detector.fastRelease = onePoleCoefficient (fastReleaseMs, sampleRate);
    detector.slowAttack = onePoleCoefficient (slowAttackMs, sampleRate);
    detector.slowRelease = onePoleCoefficient (slowReleaseMs, sampleRate);
    detector.hasSettings = false;   // coefficients depend on the sample rate, so force a recompute
    resetDetector (detector);
}

void configureDetector (Detector& detector, const DetectorSettings& settings)
{
    if (detector.hasSettings && sameSettings (detector.settings, settings))
        return;

    detector.settings = settings;
    detector.hasSettings = true;
    detector.thresholdLinear = std::pow (10.0, static_cast<double> (settings.thresholdDb) / 20.0);
    detector.holdoffSamples = static_cast<int> (static_cast<double> (settings.holdoffMs) * 0.001 * detector.sampleRate);

    detector.lowCutActive = static_cast<double> (settings.lowCutHz) > minCutHz;
    detector.highCutActive = static_cast<double> (settings.highCutHz) < maxCutHz;
    if (detector.lowCutActive)
        setCoefficients (detector.lowCut, highPassCoefficients (static_cast<double> (settings.lowCutHz), detector.sampleRate));
    if (detector.highCutActive)
        setCoefficients (detector.highCut, lowPassCoefficients (static_cast<double> (settings.highCutHz), detector.sampleRate));
}

DetectorOutput tickDetector (Detector& detector, float keyMono)
{
    double key = static_cast<double> (keyMono);
    if (detector.lowCutActive)
        key = tickBiquad (detector.lowCut, key);
    if (detector.highCutActive)
        key = tickBiquad (detector.highCut, key);

    const double level = std::fabs (key);
    detector.fast = followPeak (detector.fast, level, detector.fastAttack, detector.fastRelease);
    detector.slow = followPeak (detector.slow, level, detector.slowAttack, detector.slowRelease);

    const bool aboveThreshold = detector.fast > detector.thresholdLinear;

    float envelope = 0.0f;
    if (aboveThreshold)
    {
        const double aboveDb = 20.0 * std::log10 (detector.fast / detector.thresholdLinear);
        envelope = static_cast<float> (std::clamp (aboveDb / envelopeRangeDb, 0.0, 1.0));
    }

    if (detector.fast < detector.slow)
        detector.armed = true;
    if (detector.holdoffRemaining > 0)
        --detector.holdoffRemaining;

    // Higher sensitivity fires on a smaller rise: the ratio falls from 2 at 0% to 1 at 100%.
    const bool rising = detector.fast > detector.slow * (2.0 - static_cast<double> (detector.settings.sensitivity));
    const bool onset = detector.armed && detector.holdoffRemaining == 0 && aboveThreshold && rising;
    if (onset)
    {
        detector.armed = false;
        detector.holdoffRemaining = detector.holdoffSamples;
    }

    return DetectorOutput { envelope, onset, static_cast<float> (key) };
}

} // namespace ratchet
