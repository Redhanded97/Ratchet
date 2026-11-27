#pragma once

// Shared data types for the Ratchet engine. This header is the contract between
// the DSP library, the plug-in shell and the editor. Everything here is plain
// data: trivially copyable, no allocation, safe to hand across threads by value.

#include <array>
#include <optional>
#include <span>

namespace ratchet
{

inline constexpr int maxPatternSteps = 32;
inline constexpr int numPresetSlots = 16;

/** Display frames are emitted by the engine at this rate, one per (sampleRate / rate) samples. */
inline constexpr double displayFrameRateHz = 100.0;

enum class CaptureMode { retro, live };
enum class EngineMode { hits, grains };
enum class SidechainMode { off, trigger, gate, duck, modulate, capture };
enum class GrainWindow { hann, tukey, pluck, swell };
enum class FilterType { off, lowPass, highPass, bandPass };
enum class ModTarget { none, repeats, sliceLength, mix, filterCutoff, crush };
enum class QuantiseGrid { off, thirtySecond, sixteenth };
enum class SnapScale { chromatic, major, minor, majorPentatonic, minorPentatonic, blues, dorian, mixolydian };

// ---- Note divisions -------------------------------------------------------
// A division index runs 0..numDivisions-1. Denominators 1, 2, 4 ... 128, and for
// each denominator three feels in the order straight, dotted, triplet.
// index = denominatorIndex * 3 + feelIndex. 1/16 straight is index 12.

inline constexpr int numDivisionDenominators = 8;
inline constexpr int numDivisions = numDivisionDenominators * 3;
inline constexpr int defaultDivisionIndex = 12;

/** Length of a division in quarter notes: 4 / denominator, times 1.5 (dotted) or 2/3 (triplet). */
constexpr double divisionQuarters (int divisionIndex)
{
    const int denominator = 1 << (divisionIndex / 3);
    const int feel = divisionIndex % 3;
    const double straight = 4.0 / static_cast<double> (denominator);
    return feel == 0 ? straight : (feel == 1 ? straight * 1.5 : straight * 2.0 / 3.0);
}

// ---- Step pattern ---------------------------------------------------------

/** One step of the pattern. Empty optionals follow the panel value. */
struct Step
{
    bool on;
    std::optional<int> repeats;        // 1..64; nullopt = use EngineParams::repeats
    std::optional<int> sliceDivision;  // division index; nullopt = use the panel slice
    int pitchSemitones;                // transposes every hit of this step, -12..+12
    bool reverse;                      // forces every hit of this step backwards
    float chance;                      // 0..1 probability that the step fires
};

struct Pattern
{
    int length;                                  // 1..maxPatternSteps
    std::array<Step, maxPatternSteps> steps;
};

// ---- Parameters -----------------------------------------------------------

/** Every engine setting in engine units, read once per block by the caller.
    Percentages are 0..1. The engine smooths or latches these itself. */
struct EngineParams
{
    // Grid and event shape
    double gridQuarters;         // trigger grid step in quarter notes
    double gateQuarters;         // length of one event in quarter notes
    bool sliceSync;              // true: slice = sliceQuarters, false: slice = sliceMs
    double sliceQuarters;
    double sliceMs;              // 1..500
    int repeats;                 // 1..64 hits per event
    float curve;                 // -1..+1, gamma = 4^(-curve); positive accelerates
    float gateLength;            // 0.05..1 sounding share of each hit
    float decay;                 // 0..1 level drop per hit; hit gain = (1 - decay)^i
    float pitchStep;             // -12..+12 semitones per hit
    float scan;                  // -1..+1 slice lengths the slice start moves per hit
    float reverseChance;         // 0..1 chance a hit (or grain) plays backwards
    CaptureMode capture;
    float smoothMs;              // 0.5..20 fade length
    float swing;                 // 0..1; delays every second grid line by swing / 3 of a step
    EngineMode mode;
    std::optional<int> snapKey;  // 0 = C .. 11 = B; nullopt = Pitch Snap off
    SnapScale snapScale;

    // Grain mode
    float grainSizeMs;           // 5..200
    float density;               // 1..8 overlap; spawn interval = size / density
    float spray;                 // 0..1 random start offset within the slice
    float pitchScatter;          // 0..12 semitones of random rate per grain
    GrainWindow window;
    float spread;                // 0..1 pan spread (alternating for hits, random for grains)

    // Sidechain
    SidechainMode scMode;
    float scThresholdDb;         // -60..0
    float scSensitivity;         // 0..1
    float scHoldoffMs;           // 30..500
    float scLowCutHz;            // 20..20000
    float scHighCutHz;           // 20..20000
    QuantiseGrid scQuantise;
    bool scListen;               // route the filtered key to the output

    // MIDI
    QuantiseGrid midiQuantise;

    // Envelope modulation
    ModTarget modTarget1;
    float modDepth1;             // -1..+1
    ModTarget modTarget2;
    float modDepth2;             // -1..+1

    // Glitch extras
    int crushBits;               // 16..2, reached at event end
    int crushRateDivisor;        // 1..64 sample-rate hold, reached at event end
    FilterType filterType;
    float filterStartHz;         // 20..20000
    float filterEndHz;           // 20..20000
    float tapeStop;              // 0..1 slow-down depth across the event
    float scatter;               // 0..1 chance a hit takes a random earlier grid slice
    float feedback;              // 0..0.9 wet signal written back into the ring
    int seed;                    // 0..999
    bool hold;                   // freeze the write head
    float mix;                   // 0..1 wet level during events
    bool bypass;
};

// ---- Per-block inputs -----------------------------------------------------

/** Host transport for the first sample of the block. The caller substitutes the
    last known value for any field the host did not supply. */
struct HostTime
{
    double bpm;
    double ppqPosition;
    double ppqLastBarStart;
    int timeSigNumerator;
    int timeSigDenominator;
    bool playing;
};

enum class MidiEventType { noteOn, noteOff, controller, pitchBend };

struct MidiEvent
{
    int sampleOffset;    // position inside the block
    MidiEventType type;
    int number;          // note number or controller number; 0 for pitch bend
    float value;         // velocity 0..1, controller 0..1, pitch bend -1..+1
};

/** Audio for one block. left/right are the main bus, processed in place; they
    have equal length and never alias. The key spans are empty when no sidechain
    is connected, otherwise they have the same length as left. */
struct AudioBlock
{
    std::span<float> left;
    std::span<float> right;
    std::span<const float> keyLeft;
    std::span<const float> keyRight;
};

// ---- Display --------------------------------------------------------------

/** One slice of metering data for the editor's waveform strip. */
struct DisplayFrame
{
    float inputPeak;             // peak of the captured signal over this frame
    float wetPeak;               // peak of the wet signal over this frame
    bool eventActive;            // a ratchet event is sounding
    int step;                    // pattern step under the playhead, -1 when none
    float sliceStartSecondsAgo;  // start of the active slice, relative to this frame
    float sliceLengthSeconds;    // 0 when no event is active
};

} // namespace ratchet
