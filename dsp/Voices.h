#pragma once

// Capture ring and the voice pool that replays it. A voice is one hit or one
// grain: it reads a slice of the ring with 4-point Hermite interpolation,
// wraps inside the slice and shapes itself with a fade or a grain window.

#include "dsp/Types.h"

#include <array>
#include <cstdint>
#include <vector>

namespace ratchet
{

inline constexpr int numVoices = 32;
inline constexpr int windowTableSize = 1024;
inline constexpr int numGrainWindows = 4;

using WindowTable = std::array<float, windowTableSize>;

/** Grain envelopes, indexed by GrainWindow. */
using WindowTables = std::array<WindowTable, numGrainWindows>;

struct StereoSample
{
    float left;
    float right;
};

/** Always-recording stereo capture buffer. Positions are running sample counts into the
    capture stream; the power-of-two length turns wrapping into a bit-mask. */
struct Ring
{
    std::vector<float> left;
    std::vector<float> right;
    std::int64_t mask = 0;         // length - 1
    std::int64_t writeIndex = 0;   // capture-stream index of the next sample to write
};

/** One hit or grain. */
struct Voice
{
    bool active;
    bool grain;            // true: shaped by a window table; false: raised-cosine fade in and out
    bool reverse;          // reads from the slice end backwards
    GrainWindow window;    // grain envelope
    double sliceStart;     // capture-stream index of the slice start
    double sliceLength;    // samples; fractional so a snapped buzz stays in tune
    double travel;         // distance played along the slice so far, unwrapped
    double rate;           // slice samples per output sample before the global rate scale
    int length;            // lifetime in samples
    int age;               // samples played so far
    int fadeLength;        // hit fade in and fade out
    double edgeFade;       // fade around the slice wrap point, in slice samples
    float gain;
    float panLeft;
    float panRight;
    int killLength;        // early fade-out length; 0 while the voice is not being faded out
    int killRemaining;
};

/** Raised-cosine ramp: 0 at position <= 0, 1 at position >= 1. */
double raisedCosine (double position);

/** Builds the Hann, Tukey, Pluck and Swell tables. */
WindowTables makeWindowTables();

/** Appends one sample to the capture stream. */
void writeRing (Ring& ring, StereoSample sample);

/** Adds to the sample written last (the feedback path). */
void addToNewest (Ring& ring, StereoSample sample);

/** Hermite read at a fractional capture-stream position, kept inside what the ring holds. */
StereoSample readRing (const Ring& ring, double position);

/** Renders one sample of a voice and advances it. rateScale multiplies the voice's own rate. */
StereoSample tickVoice (Voice& voice, const Ring& ring, const WindowTables& windows, double rateScale);

/** Starts an early fade-out; the voice frees its slot when the fade ends. A voice that is
    already fading keeps its current fade. */
void fadeOutVoice (Voice& voice, int fadeSamples);

/** Fades out every active voice. */
void fadeOutAllVoices (std::array<Voice, numVoices>& voices, int fadeSamples);

/** Returns the slot for a new voice. Taking the last free slot starts a fade on the oldest
    voice so the pool never stays full. */
int allocateVoice (std::array<Voice, numVoices>& voices, int stealFadeSamples);

} // namespace ratchet
