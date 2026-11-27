#pragma once

// Pitch Snap: quantises a buzz frequency to the nearest note of a key and scale.
// Frozen contract with the engine.

#include "dsp/Types.h"

namespace ratchet
{

/** Returns the frequency of the scale note nearest to frequencyHz (nearest in cents).
    keyRoot is 0 = C .. 11 = B, tuned to A4 = 440 Hz equal temperament. Pure function. */
double snapFrequencyToScale (double frequencyHz, int keyRoot, SnapScale scale);

} // namespace ratchet
