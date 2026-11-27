#pragma once

// The Ratchet engine: capture ring, clock, voices, sidechain and wet effects.
// The three function signatures below are a frozen contract with the plug-in
// shell. The contents of struct Engine belong to the engine implementation.

#include "dsp/Clock.h"
#include "dsp/Detector.h"
#include "dsp/Fx.h"
#include "dsp/Types.h"
#include "dsp/Voices.h"

#include <array>
#include <cstdint>

namespace ratchet
{

inline constexpr int eventQueueCapacity = 64;
inline constexpr int maxHeldNotes = 16;

/** One ratchet event: the values latched when it fired, plus its spawn cursor.
    Latched values never change while the event sounds. */
struct Event
{
    bool active;                    // still spawning hits or grains
    bool looping;                   // MIDI slice key: repeats one slice until note-off
    bool replacedAtEnd;             // another event starts as this one ends, so the dry signal stays out
    bool fromMidi;
    int presetSlot = -1;            // preset bank entry supplying the continuous values; -1 = the panel
    EngineParams params;            // the settings the event fired with
    std::int64_t startSample;       // engine sample clock at fire
    std::int64_t lengthInSamples;   // lengthSamples rounded down
    double lengthSamples;           // gate window S
    double sliceStart;              // capture-stream index of the slice start
    double baseSliceLength;         // slice length before the mod wheel and Pitch Snap
    double sliceLength;             // L, fractional so a snapped buzz stays in tune
    double gridSamples;             // one grid step, for Scatter
    int stepsPerBar;
    int repeats;
    double gamma;                   // hit i starts at S * (i / repeats)^gamma
    int pitchSemitones;             // step transposition
    bool forceReverse;
    float velocity;
    std::int64_t bar;               // random-draw coordinates
    int step;
    int nextHit;
    double nextHitTime;             // start of the next hit, in samples from the event start
    int nextGrain;
    double nextGrainTime;
    int smoothSamples;
    int attackSamples;              // event envelope rise, equal to the first hit's fade
    int releaseSamples;             // event envelope fall, equal to the last hit's fade
};

enum class QueuedEventType { gridLine, midi };

struct QueuedEvent
{
    int offset;                // sample inside the block
    QueuedEventType type;
    StepPosition position;     // gridLine only
    MidiEvent midi;            // midi only
};

/** Grid and MIDI events of the stretch being rendered, sorted by offset. */
struct EventQueue
{
    std::array<QueuedEvent, eventQueueCapacity> items;
    int size;
    int next;                  // first event not dispatched yet
};

struct HeldNote
{
    int note;
    float velocity;
};

/** MIDI performance state. */
struct MidiState
{
    std::array<HeldNote, maxHeldNotes> held;   // slice and preset keys, newest last
    int heldCount;
    int soundingNote = -1;                     // key whose event was fired last; -1 when none
    bool holdKey;
    bool reverseKey;
    bool tapeStopKey;
    bool sustain;
    float wheel;                               // CC1, 0..1
    float bend;                                // -1..+1
    std::int64_t activateAt = -1;              // sample clock at which a quantised note-on fires; -1 = none
    std::int64_t refireAt = -1;                // sample clock at which a held preset key fires again; -1 = none
};

/** The values that are smoothed over 20 ms rather than latched. The filter, crush and tape
    values already include their ramp across the event, so when a new event interrupts one
    that is sounding they glide back to their start instead of jumping. */
struct ContinuousValues
{
    float wetLevel;
    float feedback;
    float filterCutoffHz;
    float crushBits;
    float crushRate;       // sample-rate divisor, rounded when applied
    float tapeFactor;      // tape-stop playback rate, 1 = normal speed
    float wheel;
    float bendSemitones;
};

struct DisplayAccumulator
{
    float inputPeak;
    float wetPeak;
    int samples;
};

/** All engine state. Default-constructible; owns its buffers after prepare(). */
struct Engine
{
    double sampleRate = 0.0;
    float smoothingCoefficient = 0.0f;
    float bypassStep = 0.0f;
    int wetTailSamples = 0;
    int displayInterval = 0;

    Ring ring;
    WindowTables windows {};
    std::array<Voice, numVoices> voices {};
    Event event {};
    EventQueue queue {};
    ClockState clock {};
    MidiState midi {};

    Detector detector {};
    DetectorOutput key {};             // detector output for the current sample
    Svf filterLeft {};
    Svf filterRight {};
    Crusher crusherLeft {};
    Crusher crusherRight {};

    EngineParams liveParams {};        // source of the continuous values: the panel or a preset
    ContinuousValues smoothed {};
    std::int64_t sampleClock = 0;      // samples processed since reset
    std::int64_t onsetFireAt = -1;     // sample clock at which a quantised sidechain onset fires; -1 = none
    double envelopePhase = 0.0;        // event envelope position, 0..1 before the raised cosine
    double envelopeStep = 0.0;         // per-sample change of envelopePhase
    int wetTailRemaining = 0;          // samples the wet path keeps running after the last voice
    float bypassMix = 0.0f;            // 0 = engine output, 1 = dry input
    float tapeKeyAmount = 0.0f;        // 0 = normal speed, 1 = halted by the Tape stop key (note 28)
    DisplayAccumulator display {};
};

/** Everything process() reads for one block besides the audio. */
struct ProcessContext
{
    const EngineParams& params;
    const Pattern& pattern;
    const HostTime& host;
    std::span<const MidiEvent> midi;            // sorted by sampleOffset
    std::span<const EngineParams> presetBank;   // numPresetSlots entries, fired by MIDI notes 48..63
    bool presetJustLoaded;                      // true for the one block after a preset load: fade active voices over 10 ms
};

/** Allocates every buffer for the given sample rate. Not real-time safe.
    Call again whenever the sample rate or maximum block size changes. */
void prepare (Engine& engine, double sampleRate, int maxBlockSize);

/** Silences all voices and clears the capture ring. Real-time safe. */
void reset (Engine& engine);

/** Renders one block in place. Real-time safe: no allocation, locks or I/O.
    Writes up to displayOut.size() frames and returns how many were written. */
int process (Engine& engine, const ProcessContext& context, AudioBlock audio, std::span<DisplayFrame> displayOut);

} // namespace ratchet
