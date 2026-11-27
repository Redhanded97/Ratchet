#include "dsp/Clock.h"

#include <algorithm>
#include <cmath>

namespace ratchet
{
namespace
{

constexpr double fallbackBpm = 120.0;
// Wider than any host's tempo range (some go down to 1 BPM), so the engine's tempo always
// equals the host's and a slow tempo is not mistaken for a transport jump. The limits only
// stop an absurd value from flooding the grid.
constexpr double minBpm = 1.0;
constexpr double maxBpm = 2000.0;
constexpr double jumpToleranceSamples = 1.0;
constexpr double lineTolerance = 1.0e-6;   // in steps or bars: absorbs floating-point noise on a line

double usableBpm (double hostBpm)
{
    return std::isfinite (hostBpm) && hostBpm > 0.0 ? std::clamp (hostBpm, minBpm, maxBpm) : fallbackBpm;
}

double barLengthQuarters (int numerator, int denominator)
{
    return numerator > 0 && denominator > 0 ? static_cast<double> (numerator) * 4.0 / static_cast<double> (denominator) : 4.0;
}

} // namespace

std::int64_t roundToSample (double samples)
{
    // Half-sample ties are common (a 1/16 at 120 BPM and 44.1 kHz is 5512.5 samples). The small
    // bias makes a tie round the same way whatever floating-point noise the block start adds,
    // so a grid line lands on the same sample at every host block size.
    return static_cast<std::int64_t> (std::floor (samples + 0.5 + lineTolerance));
}

BlockClock deriveBlockClock (const ClockState& state, const HostTime& host, double sampleRate)
{
    const double samplesPerQuarter = sampleRate * 60.0 / usableBpm (host.bpm);
    const double barQuarters = barLengthQuarters (host.timeSigNumerator, host.timeSigDenominator);

    if (host.playing)
    {
        const double errorSamples = std::abs (host.ppqPosition - state.nextPpq) * samplesPerQuarter;
        const bool jumped = ! state.wasPlaying || errorSamples > jumpToleranceSamples;
        return BlockClock { samplesPerQuarter, host.ppqPosition, host.ppqLastBarStart, barQuarters, true, jumped };
    }

    // Transport stopped: free-run so live input can still be ratcheted. The counter restarts
    // from zero when the transport stops, so the free-running pattern always begins at step 0.
    const double freeRunPpq = state.wasPlaying ? 0.0 : state.nextPpq;
    return BlockClock { samplesPerQuarter, freeRunPpq, 0.0, barQuarters, false, state.wasPlaying };
}

ClockState advanceClock (const BlockClock& clock, int numSamples)
{
    return ClockState { clock.playing, ppqAtSample (clock, numSamples) };
}

double ppqAtSample (const BlockClock& clock, int offset)
{
    return clock.ppqStart + static_cast<double> (offset) / clock.samplesPerQuarter;
}

StepPosition stepPositionAt (const BlockClock& clock, double ppq, double gridQuarters)
{
    const double sinceBarStart = ppq - clock.barStartPpq;
    const double barsAhead = std::floor (sinceBarStart / clock.barQuarters + lineTolerance);
    const double barPhase = sinceBarStart - barsAhead * clock.barQuarters;
    const std::int64_t firstBar = std::llround (clock.barStartPpq / clock.barQuarters);
    const int step = static_cast<int> (std::floor (barPhase / gridQuarters + lineTolerance));
    return StepPosition { firstBar + static_cast<std::int64_t> (barsAhead), std::max (0, step) };
}

GridLine gridLineAt (const BlockClock& clock, double gridQuarters, float swing, std::int64_t lineIndex)
{
    const double linePpq = static_cast<double> (lineIndex) * gridQuarters;
    const StepPosition position = stepPositionAt (clock, linePpq, gridQuarters);
    const double swingQuarters = position.stepInBar % 2 == 1 ? static_cast<double> (swing) / 3.0 * gridQuarters : 0.0;
    const double offset = (linePpq + swingQuarters - clock.ppqStart) * clock.samplesPerQuarter;
    return GridLine { roundToSample (offset), position };
}

std::int64_t firstGridLineInBlock (const BlockClock& clock, double gridQuarters, float swing)
{
    // Start one line early: swing can push a line that sits before the block start into the block.
    std::int64_t lineIndex = static_cast<std::int64_t> (std::ceil (clock.ppqStart / gridQuarters)) - 1;

    for (int attempt = 0; attempt < 3 && gridLineAt (clock, gridQuarters, swing, lineIndex).offset < 0; ++attempt)
        ++lineIndex;

    return lineIndex;
}

int samplesToNextLine (const BlockClock& clock, int offset, double lineQuarters)
{
    const double ppq = ppqAtSample (clock, offset);
    const double nextLinePpq = std::ceil (ppq / lineQuarters - lineTolerance) * lineQuarters;
    const std::int64_t samples = roundToSample ((nextLinePpq - ppq) * clock.samplesPerQuarter);
    return static_cast<int> (std::max<std::int64_t> (0, samples));
}

} // namespace ratchet
