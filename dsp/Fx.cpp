#include "dsp/Fx.h"

#include <algorithm>
#include <cmath>

// Wet-path effects: TPT state-variable filter, bit/rate crusher, output soft clip.

namespace ratchet
{

namespace
{

constexpr double pi = 3.14159265358979323846;
constexpr double svfQ = 0.707;
constexpr double minCutoffHz = 20.0;
constexpr double maxCutoffFractionOfSampleRate = 0.45;   // keeps tan() finite and the filter well-behaved

constexpr float transparentBits = 16.0f;
constexpr float minBits = 2.0f;

/** Below this magnitude softClip is the identity. Tune the curve by ear here. */
constexpr float softClipKnee = 0.5f;
/** Largest float below 1, so the output never reaches full scale even when rounding would. */
constexpr float softClipCeiling = 0.99999994f;

/** Rounds to the nearest of 2^(bits-1) - 1 steps per polarity; the input is limited to +/-1. */
float quantise (float input, float bits)
{
    if (bits >= transparentBits)
        return input;
    const float steps = std::exp2 (std::max (bits, minBits) - 1.0f) - 1.0f;
    return std::round (std::clamp (input, -1.0f, 1.0f) * steps) / steps;
}

} // namespace

void resetSvf (Svf& filter)
{
    filter.ic1eq = 0.0;
    filter.ic2eq = 0.0;
}

void setSvf (Svf& filter, FilterType type, double cutoffHz, double sampleRate)
{
    filter.type = type;
    if (type == FilterType::off)
        return;

    const double cutoff = std::clamp (cutoffHz, minCutoffHz, sampleRate * maxCutoffFractionOfSampleRate);
    const double g = std::tan (pi * cutoff / sampleRate);
    filter.k = 1.0 / svfQ;
    filter.a1 = 1.0 / (1.0 + g * (g + filter.k));
    filter.a2 = g * filter.a1;
    filter.a3 = g * filter.a2;
}

float tickSvf (Svf& filter, float input)
{
    if (filter.type == FilterType::off)
        return input;

    const double x = static_cast<double> (input);
    const double v3 = x - filter.ic2eq;
    const double band = filter.a1 * filter.ic1eq + filter.a2 * v3;
    const double low = filter.ic2eq + filter.a2 * filter.ic1eq + filter.a3 * v3;
    filter.ic1eq = 2.0 * band - filter.ic1eq;
    filter.ic2eq = 2.0 * low - filter.ic2eq;

    switch (filter.type)
    {
        case FilterType::lowPass: return static_cast<float> (low);
        case FilterType::bandPass: return static_cast<float> (band);
        case FilterType::highPass: return static_cast<float> (x - filter.k * band - low);
        case FilterType::off: break;
    }
    return input;
}

void resetCrusher (Crusher& crusher)
{
    crusher.samplesUntilCapture = 0;
    crusher.held = 0.0f;
}

float tickCrusher (Crusher& crusher, float input, float bits, int rateDivisor)
{
    if (crusher.samplesUntilCapture <= 0)
    {
        crusher.held = quantise (input, bits);
        crusher.samplesUntilCapture = rateDivisor;
    }
    --crusher.samplesUntilCapture;
    return crusher.held;
}

float softClip (float input)
{
    const float magnitude = std::fabs (input);
    if (magnitude <= softClipKnee)
        return input;

    // Rational curve above the knee: value and slope match the identity at the knee, then approach 1.
    const float room = 1.0f - softClipKnee;
    const float excess = (magnitude - softClipKnee) / room;
    const float clipped = std::min (1.0f - room / (1.0f + excess), softClipCeiling);
    return std::copysign (clipped, input);
}

} // namespace ratchet
