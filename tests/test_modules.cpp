#include "Check.h"
#include "dsp/Detector.h"
#include "dsp/Fx.h"
#include "dsp/Scales.h"

#include <cmath>
#include <cstdint>
#include <set>
#include <vector>

// Behaviour checks for the detector, filter, crusher, soft clip and pitch snap.

using namespace ratchet;

namespace
{

constexpr double pi = 3.14159265358979323846;
constexpr double sampleRate = 48000.0;

std::vector<float> silence (double seconds)
{
    return std::vector<float> (static_cast<std::size_t> (seconds * sampleRate), 0.0f);
}

/** Adds a decaying sine burst starting at startSeconds. */
void addBurst (std::vector<float>& signal, double startSeconds, double frequencyHz, double amplitude, double decaySeconds)
{
    const std::size_t start = static_cast<std::size_t> (startSeconds * sampleRate);
    for (std::size_t i = start; i < signal.size(); ++i)
    {
        const double t = static_cast<double> (i - start) / sampleRate;
        signal[i] += static_cast<float> (amplitude * std::sin (2.0 * pi * frequencyHz * t) * std::exp (-t / decaySeconds));
    }
}

std::vector<float> sine (double frequencyHz, double amplitude, double seconds)
{
    std::vector<float> signal = silence (seconds);
    for (std::size_t i = 0; i < signal.size(); ++i)
        signal[i] = static_cast<float> (amplitude * std::sin (2.0 * pi * frequencyHz * static_cast<double> (i) / sampleRate));
    return signal;
}

std::vector<double> runOnsetsSeconds (const std::vector<float>& key, const DetectorSettings& settings)
{
    Detector detector;
    prepareDetector (detector, sampleRate);
    configureDetector (detector, settings);
    std::vector<double> onsets;
    for (std::size_t i = 0; i < key.size(); ++i)
        if (tickDetector (detector, key[i]).onset)
            onsets.push_back (static_cast<double> (i) / sampleRate);
    return onsets;
}

float lastEnvelope (const std::vector<float>& key, const DetectorSettings& settings)
{
    Detector detector;
    prepareDetector (detector, sampleRate);
    configureDetector (detector, settings);
    float envelope = 0.0f;
    for (const float sample : key)
        envelope = tickDetector (detector, sample).envelope;
    return envelope;
}

double rms (const std::vector<float>& signal, std::size_t from)
{
    double sum = 0.0;
    for (std::size_t i = from; i < signal.size(); ++i)
        sum += static_cast<double> (signal[i]) * static_cast<double> (signal[i]);
    return std::sqrt (sum / static_cast<double> (signal.size() - from));
}

/** Gain in dB of a filter type at one frequency, measured on a steady sine after the transient. */
double filterGainDb (FilterType type, double cutoffHz, double frequencyHz)
{
    Svf filter;
    resetSvf (filter);
    setSvf (filter, type, cutoffHz, sampleRate);
    std::vector<float> signal = sine (frequencyHz, 0.5, 1.0);
    for (float& sample : signal)
        sample = tickSvf (filter, sample);
    return 20.0 * std::log10 (rms (signal, signal.size() / 2) / (0.5 / std::sqrt (2.0)));
}

DetectorSettings defaultSettings()
{
    return DetectorSettings { -30.0f, 0.5f, 100.0f, 20.0f, 20000.0f };
}

void testDetector()
{
    std::vector<float> kicks = silence (2.0);
    const std::vector<double> starts { 0.1, 0.5, 0.9, 1.3, 1.7 };
    for (const double start : starts)
        addBurst (kicks, start, 60.0, 0.8, 0.04);

    const std::vector<double> onsets = runOnsetsSeconds (kicks, defaultSettings());
    CHECK (onsets.size() == starts.size());
    for (std::size_t i = 0; i < onsets.size() && i < starts.size(); ++i)
        CHECK (onsets[i] >= starts[i] && onsets[i] - starts[i] < 0.002);

    // Two bursts 60 ms apart with a 150 ms holdoff: only the first may fire.
    std::vector<float> doubleHit = silence (1.0);
    addBurst (doubleHit, 0.1, 60.0, 0.8, 0.02);
    addBurst (doubleHit, 0.16, 60.0, 0.8, 0.02);
    DetectorSettings holdoff = defaultSettings();
    holdoff.holdoffMs = 150.0f;
    CHECK (runOnsetsSeconds (doubleHit, holdoff).size() == 1);
    holdoff.holdoffMs = 30.0f;
    CHECK (runOnsetsSeconds (doubleHit, holdoff).size() == 2);

    CHECK (lastEnvelope (sine (1000.0, 0.001, 0.5), defaultSettings()) == 0.0f);
    CHECK (lastEnvelope (sine (1000.0, 0.1, 0.5), defaultSettings()) > 0.0f);

    std::vector<float> hats = silence (2.0);
    for (const double start : starts)
        addBurst (hats, start, 5000.0, 0.8, 0.02);
    CHECK (runOnsetsSeconds (hats, defaultSettings()).size() == starts.size());
    DetectorSettings cut = defaultSettings();
    cut.highCutHz = 150.0f;
    CHECK (runOnsetsSeconds (hats, cut).empty());
}

void testSvf()
{
    CHECK (filterGainDb (FilterType::lowPass, 500.0, 5000.0) < -20.0);
    CHECK (std::fabs (filterGainDb (FilterType::lowPass, 500.0, 50.0)) < 1.0);
    CHECK (filterGainDb (FilterType::highPass, 500.0, 50.0) < -20.0);
    CHECK (std::fabs (filterGainDb (FilterType::highPass, 500.0, 5000.0)) < 1.0);

    Svf off;
    resetSvf (off);
    setSvf (off, FilterType::off, 500.0, sampleRate);
    bool exact = true;
    for (int i = 0; i < 100; ++i)
        exact = exact && tickSvf (off, 0.1f * static_cast<float> (i) - 3.3f) == 0.1f * static_cast<float> (i) - 3.3f;
    CHECK (exact);

    Svf sweep;
    resetSvf (sweep);
    std::uint32_t state = 12345u;
    const int length = 48000;
    bool bounded = true;
    for (int i = 0; i < length; ++i)
    {
        state = state * 1664525u + 1013904223u;
        const float noise = static_cast<float> (state >> 8) / 8388608.0f - 1.0f;
        setSvf (sweep, FilterType::bandPass, 200.0 + 3800.0 * i / length, sampleRate);
        const float out = tickSvf (sweep, noise);
        bounded = bounded && std::isfinite (out) && std::fabs (out) < 10.0f;
    }
    CHECK (bounded);
}

void testCrusher()
{
    Crusher crusher;
    resetCrusher (crusher);
    bool exact = true;
    for (int i = 0; i < 100; ++i)
    {
        const float x = 0.0137f * static_cast<float> (i) - 0.6f;
        exact = exact && tickCrusher (crusher, x, 16.0f, 1) == x;
    }
    CHECK (exact);

    resetCrusher (crusher);
    std::set<float> levels;
    for (int i = 0; i < 1000; ++i)
        levels.insert (tickCrusher (crusher, std::sin (0.05f * static_cast<float> (i)), 2.0f, 1));
    CHECK (levels.size() <= 4);
    CHECK (levels.size() >= 2);

    resetCrusher (crusher);
    bool held = true;
    float first = 0.0f;
    for (int i = 0; i < 64; ++i)
    {
        const float out = tickCrusher (crusher, 0.01f * static_cast<float> (i + 1), 16.0f, 8);
        if (i % 8 == 0)
            first = out;
        held = held && out == first && first == 0.01f * static_cast<float> (i / 8 * 8 + 1);
    }
    CHECK (held);
}

void testSoftClip()
{
    bool identity = true;
    for (int i = -500; i <= 500; ++i)
    {
        const float x = static_cast<float> (i) * 0.001f;
        identity = identity && softClip (x) == x;
    }
    CHECK (identity);

    bool monotonic = true;
    bool bounded = true;
    float previous = softClip (-100.0f);
    for (int i = -100000; i <= 100000; ++i)
    {
        const float y = softClip (static_cast<float> (i) * 0.001f);
        monotonic = monotonic && y >= previous;
        bounded = bounded && std::fabs (y) < 1.0f;
        previous = y;
    }
    CHECK (monotonic);
    CHECK (bounded);
}

void testScales()
{
    CHECK (std::fabs (snapFrequencyToScale (55.5, 9, SnapScale::minorPentatonic) - 55.0) < 0.01);
    CHECK (std::fabs (snapFrequencyToScale (440.0, 0, SnapScale::chromatic) - 440.0) < 0.01);
    CHECK (std::fabs (snapFrequencyToScale (261.7, 0, SnapScale::major) - 261.63) < 0.01);
    CHECK (std::fabs (snapFrequencyToScale (1.0 / 0.01818, 9, SnapScale::minorPentatonic) - 55.0) < 0.01);
}

} // namespace

int main()
{
    testDetector();
    testSvf();
    testCrusher();
    testSoftClip();
    testScales();
    std::printf ("%s (%d failures)\n", ratchet_test::failures() == 0 ? "PASS" : "FAIL", ratchet_test::failures());
    return ratchet_test::failures();
}
