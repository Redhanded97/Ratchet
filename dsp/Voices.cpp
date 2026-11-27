#include "dsp/Voices.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ratchet
{
namespace
{

constexpr double tukeyTaper = 0.25;     // share of the window spent in each cosine taper
constexpr double pluckAttack = 0.02;    // short rise so a Pluck grain does not start with a click
constexpr double pluckDecay = 5.0;      // exponential decay rate across the window

/** 4-point, third-order Hermite interpolation between `at` and `after`. */
float hermite (float before, float at, float after, float afterNext, float fraction)
{
    const float c1 = 0.5f * (after - before);
    const float c2 = before - 2.5f * at + 2.0f * after - 0.5f * afterNext;
    const float c3 = 0.5f * (afterNext - before) + 1.5f * (at - after);
    return ((c3 * fraction + c2) * fraction + c1) * fraction + at;
}

std::size_t ringSlot (const Ring& ring, std::int64_t index)
{
    return static_cast<std::size_t> (index & ring.mask);
}

/** Keeps a read position inside the recorded part of the ring.
    The spec asks for two things that pull against each other: a Live-mode first hit reads
    the sample just written with zero delay, and no voice reads near the write head. A
    whole-number position needs no neighbours, so it may sit on the newest sample; a
    fractional one needs two samples after it and is held that far behind the head. */
double limitToWritten (const Ring& ring, double position)
{
    const double newest = static_cast<double> (ring.writeIndex - 1);
    const double oldest = newest - static_cast<double> (ring.mask - 4);
    const bool onNewestSamples = position == std::floor (position) && position <= newest;
    const double behindHead = position > newest - 2.0 && ! onNewestSamples ? newest - 2.0 : position;
    return std::max (behindHead, oldest);
}

float lookupWindow (const WindowTable& table, double position)
{
    const double scaled = std::clamp (position, 0.0, 1.0) * static_cast<double> (windowTableSize - 1);
    const int index = std::min (static_cast<int> (scaled), windowTableSize - 2);
    const float fraction = static_cast<float> (scaled - static_cast<double> (index));
    const float from = table[static_cast<std::size_t> (index)];
    const float to = table[static_cast<std::size_t> (index + 1)];
    return from + fraction * (to - from);
}

/** The voice's own shape: a grain window, or the raised-cosine fade in and out of a hit. */
float envelopeGain (const Voice& voice, const WindowTables& windows)
{
    if (voice.grain)
        return lookupWindow (windows[static_cast<std::size_t> (voice.window)], static_cast<double> (voice.age) / static_cast<double> (voice.length));

    const int fromNearestEnd = std::min (voice.age, voice.length - voice.age);
    return static_cast<float> (raisedCosine (static_cast<double> (fromNearestEnd) / static_cast<double> (voice.fadeLength)));
}

/** De-clicks the wrap inside a slice. The spec only says a voice wraps inside its slice; a
    hard wrap clicks in the rhythm regime, so the voice dips to zero across the wrap point.
    The dip repeats every slice length, so a buzz keeps its pitch. A voice that ends before
    the slice end, or has not wrapped yet, is left alone. */
double sliceEdgeGain (const Voice& voice, double phase, double remainingTravel)
{
    const double toSliceEnd = voice.sliceLength - phase;
    const bool hasWrapped = voice.travel >= voice.sliceLength;
    const bool willWrap = remainingTravel > toSliceEnd + 1.0;
    const double afterWrap = hasWrapped ? raisedCosine (phase / voice.edgeFade) : 1.0;
    const double beforeWrap = willWrap ? raisedCosine (toSliceEnd / voice.edgeFade) : 1.0;
    return afterWrap * beforeWrap;
}

float killGain (const Voice& voice)
{
    if (voice.killLength == 0)
        return 1.0f;

    return static_cast<float> (raisedCosine (static_cast<double> (voice.killRemaining) / static_cast<double> (voice.killLength)));
}

double pluckShape (double position)
{
    const double floor = std::exp (-pluckDecay);
    const double decay = (std::exp (-pluckDecay * position) - floor) / (1.0 - floor);
    return raisedCosine (position / pluckAttack) * decay;
}

} // namespace

double raisedCosine (double position)
{
    if (position <= 0.0)
        return 0.0;

    if (position >= 1.0)
        return 1.0;

    return 0.5 - 0.5 * std::cos (std::numbers::pi * position);
}

WindowTables makeWindowTables()
{
    WindowTables tables {};

    for (int index = 0; index < windowTableSize; ++index)
    {
        const std::size_t slot = static_cast<std::size_t> (index);
        const std::size_t mirrored = static_cast<std::size_t> (windowTableSize - 1 - index);
        const double position = static_cast<double> (index) / static_cast<double> (windowTableSize - 1);
        const double fromNearestEnd = std::min (position, 1.0 - position);
        const float pluck = static_cast<float> (pluckShape (position));

        tables[static_cast<std::size_t> (GrainWindow::hann)][slot] = static_cast<float> (raisedCosine (2.0 * fromNearestEnd));
        tables[static_cast<std::size_t> (GrainWindow::tukey)][slot] = static_cast<float> (raisedCosine (fromNearestEnd / tukeyTaper));
        tables[static_cast<std::size_t> (GrainWindow::pluck)][slot] = pluck;
        tables[static_cast<std::size_t> (GrainWindow::swell)][mirrored] = pluck;
    }

    return tables;
}

void writeRing (Ring& ring, StereoSample sample)
{
    const std::size_t slot = ringSlot (ring, ring.writeIndex);
    ring.left[slot] = sample.left;
    ring.right[slot] = sample.right;
    ++ring.writeIndex;
}

void addToNewest (Ring& ring, StereoSample sample)
{
    const std::size_t slot = ringSlot (ring, ring.writeIndex - 1);
    ring.left[slot] += sample.left;
    ring.right[slot] += sample.right;
}

StereoSample readRing (const Ring& ring, double position)
{
    const double limited = limitToWritten (ring, position);
    const double whole = std::floor (limited);
    const std::int64_t index = static_cast<std::int64_t> (whole);
    const float fraction = static_cast<float> (limited - whole);
    const std::size_t at = ringSlot (ring, index);

    if (fraction == 0.0f)
        return StereoSample { ring.left[at], ring.right[at] };

    const std::size_t before = ringSlot (ring, index - 1);
    const std::size_t after = ringSlot (ring, index + 1);
    const std::size_t afterNext = ringSlot (ring, index + 2);
    return StereoSample { hermite (ring.left[before], ring.left[at], ring.left[after], ring.left[afterNext], fraction),
                          hermite (ring.right[before], ring.right[at], ring.right[after], ring.right[afterNext], fraction) };
}

StereoSample tickVoice (Voice& voice, const Ring& ring, const WindowTables& windows, double rateScale)
{
    const double step = voice.rate * rateScale;
    const double phase = std::fmod (voice.travel, voice.sliceLength);
    const double position = voice.reverse ? voice.sliceStart + voice.sliceLength - phase : voice.sliceStart + phase;
    const StereoSample source = readRing (ring, position);
    const double remainingTravel = static_cast<double> (voice.length - voice.age) * step;
    const float gain = voice.gain * envelopeGain (voice, windows) * static_cast<float> (sliceEdgeGain (voice, phase, remainingTravel)) * killGain (voice);

    voice.travel += step;
    ++voice.age;

    if (voice.killLength > 0)
        --voice.killRemaining;

    voice.active = voice.age < voice.length && (voice.killLength == 0 || voice.killRemaining > 0);
    return StereoSample { source.left * gain * voice.panLeft, source.right * gain * voice.panRight };
}

void fadeOutVoice (Voice& voice, int fadeSamples)
{
    if (! voice.active || voice.killLength > 0)
        return;

    voice.killLength = fadeSamples;
    voice.killRemaining = fadeSamples;
}

void fadeOutAllVoices (std::array<Voice, numVoices>& voices, int fadeSamples)
{
    for (Voice& voice : voices)
        fadeOutVoice (voice, fadeSamples);
}

int allocateVoice (std::array<Voice, numVoices>& voices, int stealFadeSamples)
{
    int freeSlot = -1;
    int freeCount = 0;
    int oldest = 0;
    int oldestSustaining = -1;

    for (int index = 0; index < numVoices; ++index)
    {
        const Voice& voice = voices[static_cast<std::size_t> (index)];

        if (! voice.active)
        {
            freeSlot = freeSlot < 0 ? index : freeSlot;
            ++freeCount;
            continue;
        }

        if (voice.age > voices[static_cast<std::size_t> (oldest)].age || ! voices[static_cast<std::size_t> (oldest)].active)
            oldest = index;

        if (voice.killLength == 0 && (oldestSustaining < 0 || voice.age > voices[static_cast<std::size_t> (oldestSustaining)].age))
            oldestSustaining = index;
    }

    // Nothing free even though the oldest voice is already fading: take its slot outright.
    if (freeSlot < 0)
        return oldest;

    if (freeCount == 1 && oldestSustaining >= 0)
        fadeOutVoice (voices[static_cast<std::size_t> (oldestSustaining)], stealFadeSamples);

    return freeSlot;
}

} // namespace ratchet
