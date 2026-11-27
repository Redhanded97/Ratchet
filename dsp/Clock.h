#pragma once

// Tempo clock: derives the engine's musical position from the host transport
// at the top of every block and converts grid lines to sample offsets. All
// functions here are pure; the only state is the small ClockState the engine
// carries from one block to the next.

#include "dsp/Types.h"

#include <cstdint>

namespace ratchet
{

/** What the clock remembers between blocks. */
struct ClockState
{
    bool wasPlaying;   // transport state of the previous block
    double nextPpq;    // while playing: the PPQ predicted for the next block (jump detection);
                       // while stopped: the free-running internal PPQ counter
};

/** The clock for one block. PPQ values are in quarter notes. */
struct BlockClock
{
    double samplesPerQuarter;
    double ppqStart;      // position of the block's first sample
    double barStartPpq;   // start of the bar that contains ppqStart
    double barQuarters;   // bar length
    bool playing;         // false: free-running at the last host tempo
    bool jumped;          // the position is discontinuous with the previous block
};

/** A grid position: absolute bar number and step inside that bar. */
struct StepPosition
{
    std::int64_t bar;
    int stepInBar;
};

/** One line of the trigger grid, located relative to the start of a block. */
struct GridLine
{
    std::int64_t offset;     // samples from the block start; may lie outside the block
    StepPosition position;
};

/** Rounds a sample position to the nearest sample, ties upward. */
std::int64_t roundToSample (double samples);

/** Reads the host transport. While it plays, host PPQ is the truth; a start, a stop or a
    position more than one sample away from the prediction counts as a jump. While it is
    stopped, an internal counter free-runs from zero at the last host tempo. */
BlockClock deriveBlockClock (const ClockState& state, const HostTime& host, double sampleRate);

/** The clock state to carry into the block that follows `clock`. */
ClockState advanceClock (const BlockClock& clock, int numSamples);

/** PPQ position of a sample of the block. */
double ppqAtSample (const BlockClock& clock, int offset);

/** Bar and step that contain `ppq`. A position within a millionth of a step below a line counts as on it. */
StepPosition stepPositionAt (const BlockClock& clock, double ppq, double gridQuarters);

/** Grid line `lineIndex` (at lineIndex * gridQuarters), with swing delaying odd steps of the bar by swing / 3 of a step. */
GridLine gridLineAt (const BlockClock& clock, double gridQuarters, float swing, std::int64_t lineIndex);

/** Index of the first grid line whose sample offset is at or after the block start. */
std::int64_t firstGridLineInBlock (const BlockClock& clock, double gridQuarters, float swing);

/** Samples from `offset` to the next multiple of `lineQuarters`; 0 when `offset` is on one. */
int samplesToNextLine (const BlockClock& clock, int offset, double lineQuarters);

} // namespace ratchet
