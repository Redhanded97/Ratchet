#pragma once

// Wet-path effects: state-variable filter, bit/rate crusher, output soft clip.
// The function signatures are a frozen contract with the engine. The contents
// of struct Svf and struct Crusher belong to the effects implementation.
// One instance of each per channel.

#include "dsp/Types.h"

namespace ratchet
{

/** Topology-preserving state-variable filter state for one channel. */
struct Svf
{
    FilterType type = FilterType::off;
    double k = 1.0;                 // damping, 1 / Q
    double a1 = 0.0, a2 = 0.0, a3 = 0.0;
    double ic1eq = 0.0, ic2eq = 0.0;
};

/** Clears the filter memory. Real-time safe. */
void resetSvf (Svf& filter);

/** Sets type and cutoff. Cheap enough to call per sample for sweeps. FilterType::off passes through. */
void setSvf (Svf& filter, FilterType type, double cutoffHz, double sampleRate);

/** Filters one sample. Real-time safe. */
float tickSvf (Svf& filter, float input);

/** Sample-and-hold plus quantiser state for one channel. */
struct Crusher
{
    int samplesUntilCapture = 0;
    float held = 0.0f;
};

/** Clears the hold counter and held sample. Real-time safe. */
void resetCrusher (Crusher& crusher);

/** Quantises to `bits` (16 = transparent, down to 2; fractional values allowed for ramps)
    and holds each sample for `rateDivisor` samples (1 = transparent, up to 64). */
float tickCrusher (Crusher& crusher, float input, float bits, int rateDivisor);

/** Output safety: transparent at low level, never exceeds +/-1. */
float softClip (float input);

} // namespace ratchet
