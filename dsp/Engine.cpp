#include "dsp/Engine.h"

#include "dsp/Rng.h"
#include "dsp/Scales.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>

// Signal order for every sample: detector -> events due at this sample -> capture write ->
// hit and grain spawning -> voices -> crusher, filter, soft clip -> feedback write -> mix.
// Rendering is per sample, so an event starts on its exact sample and the output does not
// depend on the host block size.

namespace ratchet
{
namespace
{

constexpr double ringSeconds = 16.0;
constexpr double maxEventQuarters = 4.0;
constexpr double minGridQuarters = 0.01;
constexpr double minSliceSeconds = 0.001;
constexpr double buzzRegimeSeconds = 0.05;       // slices this short are heard as a pitch
constexpr double smoothingSeconds = 0.02;
constexpr double smoothingTimeConstants = 3.0;   // the one-pole smoothers cover 95% of a step in smoothingSeconds
constexpr double bypassFadeSeconds = 0.01;
constexpr double presetFadeSeconds = 0.01;
constexpr double jumpFadeSeconds = 0.003;
constexpr double stealFadeSeconds = 0.001;
constexpr double wetTailSeconds = 0.02;
constexpr double hitFadeShare = 0.25;            // a fade never takes more than this share of a hit
constexpr double maxPitchSemitones = 48.0;
constexpr double tapeLevelSlope = 4.0;           // a tape stop fades the level out below a quarter speed
constexpr double middleCHz = 261.6255653;
constexpr int maxRepeats = 64;
constexpr float transparentCrushBits = 16.0f;
constexpr float minCrushBits = 2.0f;
constexpr float maxCrushRate = 64.0f;
constexpr float maxFeedback = 0.9f;
constexpr float minFilterHz = 20.0f;
constexpr float maxFilterHz = 20000.0f;
constexpr float smoothingSnap = 1.0e-6f;

// Envelope modulation ranges at a depth of 100% with the key at full level.
constexpr double modulationRepeatsFactor = 4.0;
constexpr double modulationSliceFactor = 4.0;
constexpr float modulationCutoffOctaves = 4.0f;
constexpr float modulationCrushBits = 14.0f;

constexpr int holdNote = 24;
constexpr int reverseNote = 26;
constexpr int tapeStopNote = 28;
constexpr int firstSliceNote = 36;
constexpr int firstPresetNote = 48;
constexpr int lastPresetNote = 63;
constexpr int modWheelController = 1;
constexpr int sustainController = 64;

/** Division index looped by each slice key, notes 36..47: white keys straight, black keys triplet. */
constexpr std::array<int, 12> sliceKeyDivisions { 3, 8, 6, 11, 9, 12, 14, 15, 17, 18, 20, 21 };

/** Per-block values shared by every sample of the block. */
struct BlockInfo
{
    const ProcessContext& context;
    AudioBlock audio;
    BlockClock clock;
    bool hasKey;           // a sidechain is connected; otherwise the main input keys itself
    double gridQuarters;
    float swing;
    int patternLength;
};

/** A request to start an event: the settings to latch and where they came from. */
struct Trigger
{
    EngineParams params;
    int pitchSemitones;
    bool forceReverse;
    float velocity;
    bool looping;
    bool refires;
    bool fromMidi;
    int presetSlot;
};

/** Engine state an event latches at the sample it fires. */
struct FireContext
{
    double sampleRate;
    double samplesPerQuarter;
    double barQuarters;
    double gridQuarters;
    std::int64_t sampleClock;
    std::int64_t writeIndex;
    bool hold;
    float repeatsModulation;
    float sliceModulation;
    float wheel;
    StepPosition position;
};

struct HitSpan
{
    double start;    // samples from the event start
    double length;
};

/** Where the block's grid and MIDI streams have been read up to. */
struct SegmentPlan
{
    std::int64_t nextGridLine;
    std::size_t nextMidi;
    int end;                     // first sample not covered by the queue
};

// ---- Small pure helpers ---------------------------------------------------

int secondsToSamples (double seconds, double sampleRate)
{
    return std::max (1, static_cast<int> (std::lround (seconds * sampleRate)));
}

double semitoneRatio (double semitones)
{
    return semitones == 0.0 ? 1.0 : std::exp2 (semitones / 12.0);
}

float smoothToward (float current, float target, float coefficient)
{
    const float delta = target - current;
    return std::abs (delta) < smoothingSnap ? target : current + coefficient * delta;
}

int fadeSamplesFor (int smoothSamples, double soundingLength)
{
    return std::max (1, std::min (smoothSamples, static_cast<int> (soundingLength * hitFadeShare)));
}

double quantiseQuarters (QuantiseGrid grid)
{
    switch (grid)
    {
        case QuantiseGrid::thirtySecond: return 0.125;
        case QuantiseGrid::sixteenth: return 0.25;
        case QuantiseGrid::off: break;
    }

    return 0.0;
}

bool holdEngaged (const EngineParams& panel, const MidiState& midi)
{
    return panel.hold || midi.holdKey || midi.sustain;
}

/** Envelope times depth for one target, summed over both modulation slots. */
float modulationAmount (const EngineParams& panel, ModTarget target, float envelope)
{
    if (panel.scMode != SidechainMode::modulate)
        return 0.0f;

    const float depth = (panel.modTarget1 == target ? panel.modDepth1 : 0.0f)
                      + (panel.modTarget2 == target ? panel.modDepth2 : 0.0f);
    return envelope * depth;
}

// ---- Triggers -------------------------------------------------------------

Trigger panelTrigger (const EngineParams& panel)
{
    return Trigger { panel, 0, false, 1.0f, false, false, false, -1 };
}

Trigger stepTrigger (const EngineParams& panel, const Step& step)
{
    Trigger trigger = panelTrigger (panel);
    trigger.pitchSemitones = step.pitchSemitones;
    trigger.forceReverse = step.reverse;

    if (step.repeats.has_value())
        trigger.params.repeats = *step.repeats;

    if (step.sliceDivision.has_value())
    {
        trigger.params.sliceSync = true;
        trigger.params.sliceQuarters = divisionQuarters (std::clamp (*step.sliceDivision, 0, numDivisions - 1));
    }

    return trigger;
}

/** A slice key loops one slice of its division with the panel settings until note-off. */
Trigger sliceKeyTrigger (const EngineParams& panel, int note, float velocity)
{
    Trigger trigger { panel, 0, false, velocity, true, false, true, -1 };
    trigger.params.sliceSync = true;
    trigger.params.sliceQuarters = divisionQuarters (sliceKeyDivisions[static_cast<std::size_t> (note - firstSliceNote)]);
    return trigger;
}

/** A preset key fires an event with a preset's settings and fires again every gate length. */
Trigger presetKeyTrigger (const EngineParams& preset, int slot, float velocity)
{
    return Trigger { preset, 0, false, velocity, false, true, true, slot };
}

// ---- Event construction ---------------------------------------------------

/** The panel slice in samples, with envelope modulation, capped at 1 ms and 4 quarter notes. */
double baseSliceLength (const EngineParams& params, const FireContext& context)
{
    const double panel = params.sliceSync ? params.sliceQuarters * context.samplesPerQuarter
                                          : static_cast<double> (params.sliceMs) * 0.001 * context.sampleRate;
    const double modulated = panel * std::pow (modulationSliceFactor, static_cast<double> (context.sliceModulation));
    return std::clamp (modulated, minSliceSeconds * context.sampleRate, maxEventQuarters * context.samplesPerQuarter);
}

/** Pitch Snap: in the buzz regime the slice length is the pitch, so it moves to the nearest scale note. */
double snapSliceLength (double length, const EngineParams& params, double sampleRate)
{
    if (! params.snapKey.has_value() || length > buzzRegimeSeconds * sampleRate)
        return length;

    return sampleRate / snapFrequencyToScale (sampleRate / length, *params.snapKey, params.snapScale);
}

/** The slice a hit plays: the mod wheel shortens the base slice exponentially toward 1 ms
    (wheel 0 leaves it unchanged), then Pitch Snap applies. */
double playedSliceLength (double baseLength, float wheel, const EngineParams& params, double sampleRate)
{
    const double shortest = minSliceSeconds * sampleRate;
    const double amount = std::clamp (static_cast<double> (wheel), 0.0, 1.0);
    const double wheeled = baseLength > shortest ? baseLength * std::pow (shortest / baseLength, amount) : baseLength;
    return snapSliceLength (wheeled, params, sampleRate);
}

/** Hit `index` of a gated event: it starts at S * (index / repeats)^gamma and lasts until the next hit. */
HitSpan gatedHitSpan (const Event& event, int index)
{
    const double repeats = static_cast<double> (event.repeats);
    const double from = event.lengthSamples * std::pow (static_cast<double> (index) / repeats, event.gamma);
    const double to = event.lengthSamples * std::pow (static_cast<double> (index + 1) / repeats, event.gamma);
    return HitSpan { from, to - from };
}

double soundingShare (const EngineParams& params)
{
    return std::clamp (static_cast<double> (params.gateLength), 0.05, 1.0);
}

Event makeEvent (const Trigger& trigger, const FireContext& context)
{
    const EngineParams& params = trigger.params;
    const double repeatsFactor = std::pow (modulationRepeatsFactor, static_cast<double> (context.repeatsModulation));

    Event event {};
    event.active = true;
    event.looping = trigger.looping;
    event.replacedAtEnd = trigger.refires;
    event.fromMidi = trigger.fromMidi;
    event.presetSlot = trigger.presetSlot;
    event.params = params;
    event.params.tapeStop = std::clamp (params.tapeStop, 0.0f, 1.0f);
    event.startSample = context.sampleClock;
    event.lengthSamples = std::clamp (params.gateQuarters, minGridQuarters, maxEventQuarters) * context.samplesPerQuarter;
    event.lengthInSamples = static_cast<std::int64_t> (event.lengthSamples);
    event.baseSliceLength = baseSliceLength (params, context);
    event.sliceLength = playedSliceLength (event.baseSliceLength, context.wheel, params, context.sampleRate);

    // Hold freezes the write head, so there is no live input to grab: capture falls back to Retro.
    const bool retro = params.capture == CaptureMode::retro || context.hold;
    const std::int64_t sliceStart = retro ? context.writeIndex - static_cast<std::int64_t> (event.sliceLength) : context.writeIndex;
    event.sliceStart = static_cast<double> (sliceStart);

    event.gridSamples = context.gridQuarters * context.samplesPerQuarter;
    event.stepsPerBar = static_cast<int> (std::lround (context.barQuarters / context.gridQuarters));
    event.repeats = std::clamp (static_cast<int> (std::lround (static_cast<double> (params.repeats) * repeatsFactor)), 1, maxRepeats);
    event.gamma = std::pow (4.0, -static_cast<double> (std::clamp (params.curve, -1.0f, 1.0f)));
    event.pitchSemitones = trigger.pitchSemitones;
    event.forceReverse = trigger.forceReverse;
    event.velocity = trigger.velocity;
    event.bar = context.position.bar;
    event.step = context.position.stepInBar;
    event.smoothSamples = secondsToSamples (static_cast<double> (params.smoothMs) * 0.001, context.sampleRate);

    // The dry signal crossfades out with the first hit's fade and back with the last hit's fade.
    const double share = soundingShare (params);
    const bool grains = params.mode == EngineMode::grains;
    const double firstLength = grains ? event.lengthSamples : (event.looping ? event.sliceLength : gatedHitSpan (event, 0).length) * share;
    const double lastLength = grains ? event.lengthSamples : (event.looping ? event.sliceLength : gatedHitSpan (event, event.repeats - 1).length) * share;
    event.attackSamples = fadeSamplesFor (event.smoothSamples, firstLength);
    event.releaseSamples = fadeSamplesFor (event.smoothSamples, lastLength);
    return event;
}

// ---- Voices ---------------------------------------------------------------

/** Scatter: with probability `scatter`, the hit takes its slice a whole number of grid steps
    (1 .. stepsPerBar - 1) earlier, inside the last bar. Returns that distance in samples. */
double scatterDistance (const Event& event, int index)
{
    if (event.stepsPerBar < 2 || randomUnit (event.params.seed, event.bar, event.step, index, RandomTag::hitScatter) >= event.params.scatter)
        return 0.0;

    const float draw = randomUnit (event.params.seed, event.bar, event.step, index, RandomTag::scatterSteps);
    const int steps = 1 + static_cast<int> (draw * static_cast<float> (event.stepsPerBar - 1));
    return static_cast<double> (steps) * event.gridSamples;
}

/** Balance law: the centre keeps both channels at unity, so spread 0 leaves the slice untouched. */
StereoSample panGains (float pan)
{
    return StereoSample { std::min (1.0f, 1.0f - pan), std::min (1.0f, 1.0f + pan) };
}

/** Builds hit `index`, spawned when the ring's write head is at writeIndex. The voice is
    inactive when the hit is too short to sound. */
Voice makeHitVoice (const Event& event, int index, double spanLength, double sliceLength, bool reverseKey, std::int64_t writeIndex)
{
    const EngineParams& params = event.params;
    // A looping slice key repeats the same hit, so decay, pitch step and scan do not accumulate.
    const double shapeIndex = event.looping ? 0.0 : static_cast<double> (index);
    const double semitones = shapeIndex * static_cast<double> (params.pitchStep) + static_cast<double> (event.pitchSemitones);
    const bool drawnReverse = randomUnit (params.seed, event.bar, event.step, index, RandomTag::hitReverse) < params.reverseChance;
    const StereoSample pan = panGains ((index % 2 == 0 ? -1.0f : 1.0f) * std::clamp (params.spread, 0.0f, 1.0f));

    Voice voice {};
    voice.length = static_cast<int> (spanLength * soundingShare (params));
    voice.active = voice.length >= 2;
    voice.grain = false;
    voice.reverse = event.forceReverse || reverseKey || drawnReverse;
    // A positive Scan can ask for audio that is not recorded yet when hits come faster than the
    // slice advances. The slice then stops at the newest whole slice behind the write head
    // (never earlier than the event's own slice, which in Live mode starts at the head).
    const double scanned = event.sliceStart + shapeIndex * static_cast<double> (params.scan) * sliceLength;
    const double newestRecorded = std::max (event.sliceStart, static_cast<double> (writeIndex) - sliceLength);
    voice.sliceStart = std::min (scanned, newestRecorded) - scatterDistance (event, index);
    voice.sliceLength = sliceLength;
    // Sixty-four hits of a 12-semitone step would ask for an absurd rate; four octaves is the limit.
    voice.rate = semitoneRatio (std::clamp (semitones, -maxPitchSemitones, maxPitchSemitones));
    voice.fadeLength = fadeSamplesFor (event.smoothSamples, static_cast<double> (voice.length));
    voice.edgeFade = std::max (1.0, std::min (static_cast<double> (event.smoothSamples), sliceLength * hitFadeShare));
    voice.gain = static_cast<float> (std::pow (1.0 - static_cast<double> (std::clamp (params.decay, 0.0f, 1.0f)), shapeIndex));
    voice.panLeft = pan.left;
    voice.panRight = pan.right;
    return voice;
}

/** Pitch scatter with Pitch Snap on: the interval from the key root lands on a scale note. */
double snapGrainRate (double rate, const EngineParams& params)
{
    if (! params.snapKey.has_value())
        return rate;

    const double rootHz = middleCHz * semitoneRatio (static_cast<double> (*params.snapKey));
    return snapFrequencyToScale (rootHz * rate, *params.snapKey, params.snapScale) / rootHz;
}

/** Builds grain `index`. The spec leaves the grain position open: a playhead runs through the
    slice at normal speed (so spray 0 reproduces the slice as a smeared loop) and Spray adds a
    random offset of up to one slice length. */
Voice makeGrainVoice (const Event& event, int index, double elapsed, double sampleRate, bool reverseKey)
{
    const EngineParams& params = event.params;
    const int seed = params.seed;
    const float sprayDraw = randomUnit (seed, event.bar, event.step, index, RandomTag::grainSpray);
    const float pitchDraw = randomUnit (seed, event.bar, event.step, index, RandomTag::grainPitch);
    const float panDraw = randomUnit (seed, event.bar, event.step, index, RandomTag::grainPan);
    const bool drawnReverse = randomUnit (seed, event.bar, event.step, index, RandomTag::grainReverse) < params.reverseChance;
    const double spray = static_cast<double> (std::clamp (params.spray, 0.0f, 1.0f)) * static_cast<double> (sprayDraw);
    const double semitones = static_cast<double> (params.pitchScatter) * (2.0 * static_cast<double> (pitchDraw) - 1.0)
                           + static_cast<double> (event.pitchSemitones);
    const StereoSample pan = panGains ((2.0f * panDraw - 1.0f) * std::clamp (params.spread, 0.0f, 1.0f));

    Voice voice {};
    voice.active = true;
    voice.grain = true;
    voice.reverse = event.forceReverse || reverseKey || drawnReverse;
    voice.window = params.window;
    voice.sliceStart = event.sliceStart - scatterDistance (event, index);
    voice.sliceLength = event.sliceLength;
    voice.travel = std::fmod (elapsed + spray * event.sliceLength, event.sliceLength);
    voice.rate = snapGrainRate (semitoneRatio (std::clamp (semitones, -maxPitchSemitones, maxPitchSemitones)), params);
    voice.length = std::max (2, static_cast<int> (static_cast<double> (std::clamp (params.grainSizeMs, 5.0f, 200.0f)) * 0.001 * sampleRate));
    voice.fadeLength = 1;
    voice.edgeFade = std::max (1.0, std::min (static_cast<double> (event.smoothSamples), event.sliceLength * hitFadeShare));
    // Loudness holds as the overlap rises.
    voice.gain = 1.0f / std::sqrt (std::clamp (params.density, 1.0f, 8.0f));
    voice.panLeft = pan.left;
    voice.panRight = pan.right;
    return voice;
}

void addVoice (Engine& engine, const Voice& voice)
{
    const int slot = allocateVoice (engine.voices, secondsToSamples (stealFadeSeconds, engine.sampleRate));
    engine.voices[static_cast<std::size_t> (slot)] = voice;
}

/** Starts every hit whose time has come. Hits can share a start sample when the curve bunches
    them together, so this loops, bounded by the largest repeat count. */
void spawnDueHits (Engine& engine)
{
    Event& event = engine.event;
    const std::int64_t elapsed = engine.sampleClock - event.startSample;

    for (int spawned = 0; spawned < maxRepeats; ++spawned)
    {
        const bool hitsLeft = event.looping || event.nextHit < event.repeats;

        if (! hitsLeft || elapsed < static_cast<std::int64_t> (event.nextHitTime))
            return;

        // A looping slice key re-reads the mod wheel on every pass, so the loop shortens smoothly.
        const double sliceLength = event.looping ? playedSliceLength (event.baseSliceLength, engine.smoothed.wheel, event.params, engine.sampleRate)
                                                 : event.sliceLength;
        const double spanLength = event.looping ? sliceLength : gatedHitSpan (event, event.nextHit).length;
        const Voice voice = makeHitVoice (event, event.nextHit, spanLength, sliceLength, engine.midi.reverseKey, engine.ring.writeIndex);

        if (voice.active)
            addVoice (engine, voice);

        ++event.nextHit;
        event.nextHitTime = event.looping ? event.nextHitTime + spanLength : gatedHitSpan (event, event.nextHit).start;
        event.sliceLength = sliceLength;
    }
}

/** Starts a grain every size / density samples. */
void spawnDueGrain (Engine& engine)
{
    Event& event = engine.event;
    const double elapsed = static_cast<double> (engine.sampleClock - event.startSample);

    if (elapsed < event.nextGrainTime)
        return;

    const Voice grain = makeGrainVoice (event, event.nextGrain, elapsed, engine.sampleRate, engine.midi.reverseKey);
    addVoice (engine, grain);
    ++event.nextGrain;
    event.nextGrainTime += static_cast<double> (grain.length) / static_cast<double> (std::clamp (event.params.density, 1.0f, 8.0f));
}

// ---- Event lifetime -------------------------------------------------------

/** Fires an event. Any event still sounding fades out over the Smooth time. */
void startEvent (Engine& engine, const BlockInfo& block, const Trigger& trigger, const StepPosition& position)
{
    const EngineParams& panel = block.context.params;

    if (panel.bypass)
        return;

    const float envelope = engine.key.envelope;
    const FireContext context { engine.sampleRate,
                                block.clock.samplesPerQuarter,
                                block.clock.barQuarters,
                                block.gridQuarters,
                                engine.sampleClock,
                                engine.ring.writeIndex,
                                holdEngaged (panel, engine.midi),
                                modulationAmount (panel, ModTarget::repeats, envelope),
                                modulationAmount (panel, ModTarget::sliceLength, envelope),
                                engine.midi.wheel,
                                position };
    const Event event = makeEvent (trigger, context);

    fadeOutAllVoices (engine.voices, event.smoothSamples);
    engine.event = event;
    engine.tapeKeyAmount = 0.0f;   // each event starts at full speed; a held Tape stop key slows it again
    engine.liveParams = trigger.params;
    engine.envelopeStep = 1.0 / static_cast<double> (event.attackSamples);
    engine.midi.refireAt = trigger.refires ? event.startSample + event.lengthInSamples : -1;
}

/** Ends the event early: voices fade out and the dry signal fades back over fadeSamples. */
void endEvent (Engine& engine, int fadeSamples)
{
    engine.event.active = false;
    fadeOutAllVoices (engine.voices, fadeSamples);
    engine.envelopeStep = -1.0 / static_cast<double> (fadeSamples);
    engine.midi.refireAt = -1;
}

/** The Tape stop key (note 28) acts on whatever is sounding: while held it slows playback to
    a halt over one gate length, and on release playback speeds back up over the same time. */
float stepTapeKeyAmount (float amount, bool keyHeld, double gateSamples)
{
    const float step = gateSamples >= 1.0 ? static_cast<float> (1.0 / gateSamples) : 1.0f;
    return std::clamp (amount + (keyHeld ? step : -step), 0.0f, 1.0f);
}

/** Position inside the gate window, 0..1. It holds at 1 after the window, which keeps the
    crush, filter and tape ramps at their end values for a looping key and for tails. */
float eventProgress (const Engine& engine)
{
    if (engine.event.lengthSamples <= 0.0)
        return 0.0f;

    const double elapsed = static_cast<double> (engine.sampleClock - engine.event.startSample);
    return static_cast<float> (std::clamp (elapsed / engine.event.lengthSamples, 0.0, 1.0));
}

// ---- Triggers from the grid, MIDI and the sidechain ------------------------

StepPosition playheadPosition (const BlockInfo& block, int offset)
{
    return stepPositionAt (block.clock, ppqAtSample (block.clock, offset), block.gridQuarters);
}

const Step& patternStep (const BlockInfo& block, const StepPosition& position)
{
    return block.context.pattern.steps[static_cast<std::size_t> (position.stepInBar % block.patternLength)];
}

/** Whether the pattern step on a grid line fires, as things stand at this sample. */
bool gridLineFires (const Engine& engine, const BlockInfo& block, const StepPosition& position)
{
    const EngineParams& panel = block.context.params;
    const float envelope = engine.key.envelope;
    const Step& step = patternStep (block, position);

    // A held key overrides the pattern; in Trigger mode sidechain onsets replace it.
    if (panel.bypass || engine.midi.heldCount > 0 || panel.scMode == SidechainMode::trigger)
        return false;

    if (panel.scMode == SidechainMode::gate && envelope <= 0.0f)
        return false;

    if (panel.scMode == SidechainMode::duck && envelope > 0.0f)
        return false;

    return step.on && randomUnit (panel.seed, position.bar, position.stepInBar, 0, RandomTag::stepChance) < step.chance;
}

void handleGridLine (Engine& engine, const BlockInfo& block, const StepPosition& position)
{
    if (gridLineFires (engine, block, position))
        startEvent (engine, block, stepTrigger (block.context.params, patternStep (block, position)), position);
}

/** Whether a pattern step is about to fire where the sounding event ends (within a sample:
    a fractional gate length and a rounded grid line can differ by one). */
bool gridEventFollows (const Engine& engine, const BlockInfo& block, int offset)
{
    const Event& event = engine.event;
    const std::int64_t endOffset = offset + (event.startSample + event.lengthInSamples - engine.sampleClock);
    const double endPpq = ppqAtSample (block.clock, static_cast<int> (endOffset));
    const std::int64_t lineIndex = std::llround (endPpq / block.gridQuarters);
    const GridLine line = gridLineAt (block.clock, block.gridQuarters, block.swing, lineIndex);
    return std::abs (line.offset - endOffset) <= 1 && gridLineFires (engine, block, line.position);
}

/** Spawns what is due and ends a gated event at the end of its gate window. The dry signal
    fades back in under the last hit's fade-out, unless another event takes over at that
    moment: a held preset key firing again, or the pattern's next step. Then the dry signal
    stays out, as it does between the hits of one event. */
void advanceEvent (Engine& engine, const BlockInfo& block, int offset)
{
    Event& event = engine.event;

    if (! event.active)
        return;

    const std::int64_t elapsed = engine.sampleClock - event.startSample;
    const bool ended = ! event.looping && elapsed >= event.lengthInSamples;
    const bool releaseDue = ! event.looping && ! event.replacedAtEnd && elapsed >= event.lengthInSamples - event.releaseSamples;

    if (releaseDue && ! ended && engine.envelopeStep >= 0.0)
        event.replacedAtEnd = gridEventFollows (engine, block, offset);

    // If the expected event did not come after all, the dry signal returns from the end instead.
    if ((ended || (releaseDue && ! event.replacedAtEnd)) && engine.envelopeStep >= 0.0)
        engine.envelopeStep = -1.0 / static_cast<double> (event.releaseSamples);

    if (ended)
    {
        event.active = false;
        return;
    }

    if (event.params.mode == EngineMode::grains)
        spawnDueGrain (engine);
    else
        spawnDueHits (engine);
}

/** Fires the newest held key. Events fired off the grid take their random-draw coordinates
    from the bar and step under the playhead. */
void fireHeldNote (Engine& engine, const BlockInfo& block, int offset)
{
    const HeldNote newest = engine.midi.held[static_cast<std::size_t> (engine.midi.heldCount - 1)];
    const StepPosition position = playheadPosition (block, offset);
    const std::size_t slot = static_cast<std::size_t> (std::max (0, newest.note - firstPresetNote));
    engine.midi.soundingNote = newest.note;

    if (newest.note < firstPresetNote)
        startEvent (engine, block, sliceKeyTrigger (block.context.params, newest.note, newest.velocity), position);
    else if (slot < block.context.presetBank.size())
        startEvent (engine, block, presetKeyTrigger (block.context.presetBank[slot], static_cast<int> (slot), newest.velocity), position);
    else
        endEvent (engine, engine.event.smoothSamples > 0 ? engine.event.smoothSamples : 1);   // no such preset: the key is silent
}

int heldIndexOf (const MidiState& midi, int note)
{
    for (int index = 0; index < midi.heldCount; ++index)
        if (midi.held[static_cast<std::size_t> (index)].note == note)
            return index;

    return -1;
}

void removeHeldNote (MidiState& midi, int index)
{
    for (int next = index + 1; next < midi.heldCount; ++next)
        midi.held[static_cast<std::size_t> (next - 1)] = midi.held[static_cast<std::size_t> (next)];

    --midi.heldCount;
}

/** Puts a key on top of the held stack; the oldest key drops out when the stack is full. */
void pushHeldNote (MidiState& midi, HeldNote note)
{
    const int existing = heldIndexOf (midi, note.note);

    if (existing >= 0)
        removeHeldNote (midi, existing);
    else if (midi.heldCount == maxHeldNotes)
        removeHeldNote (midi, 0);

    midi.held[static_cast<std::size_t> (midi.heldCount)] = note;
    ++midi.heldCount;
}

void handleNoteOn (Engine& engine, const BlockInfo& block, int offset, int note, float velocity)
{
    MidiState& midi = engine.midi;
    midi.holdKey = midi.holdKey || note == holdNote;
    midi.reverseKey = midi.reverseKey || note == reverseNote;
    midi.tapeStopKey = midi.tapeStopKey || note == tapeStopNote;

    if (note < firstSliceNote || note > lastPresetNote)
        return;

    pushHeldNote (midi, HeldNote { note, velocity });

    const double quantise = quantiseQuarters (block.context.params.midiQuantise);
    const int delay = quantise > 0.0 ? samplesToNextLine (block.clock, offset, quantise) : 0;
    midi.activateAt = delay > 0 ? engine.sampleClock + delay : -1;

    if (delay == 0)
        fireHeldNote (engine, block, offset);
}

void handleNoteOff (Engine& engine, const BlockInfo& block, int offset, int note)
{
    MidiState& midi = engine.midi;
    midi.holdKey = midi.holdKey && note != holdNote;
    midi.reverseKey = midi.reverseKey && note != reverseNote;
    midi.tapeStopKey = midi.tapeStopKey && note != tapeStopNote;

    const int index = heldIndexOf (midi, note);

    if (index < 0)
        return;

    if (index == midi.heldCount - 1)
        midi.activateAt = -1;   // a quantised note-on released before it fired never sounds

    removeHeldNote (midi, index);

    if (midi.heldCount == 0)
    {
        // Release: the event fades over the Smooth time and the dry signal returns.
        if (engine.event.fromMidi)
            endEvent (engine, std::max (1, engine.event.smoothSamples));

        midi.soundingNote = -1;
        return;
    }

    // Releasing the sounding key returns to the newest key still held.
    if (midi.held[static_cast<std::size_t> (midi.heldCount - 1)].note != midi.soundingNote)
        fireHeldNote (engine, block, offset);
}

void handleMidi (Engine& engine, const BlockInfo& block, int offset, const MidiEvent& event)
{
    switch (event.type)
    {
        case MidiEventType::noteOn:
            if (event.value > 0.0f)
                handleNoteOn (engine, block, offset, event.number, event.value);
            else
                handleNoteOff (engine, block, offset, event.number);
            break;

        case MidiEventType::noteOff:
            handleNoteOff (engine, block, offset, event.number);
            break;

        case MidiEventType::controller:
            if (event.number == modWheelController)
                engine.midi.wheel = std::clamp (event.value, 0.0f, 1.0f);
            else if (event.number == sustainController)
                engine.midi.sustain = event.value >= 0.5f;
            break;

        case MidiEventType::pitchBend:
            engine.midi.bend = std::clamp (event.value, -1.0f, 1.0f);
            break;
    }
}

/** A sidechain onset fires an event with the panel settings. A held key overrides it, like the pattern. */
void fireOnset (Engine& engine, const BlockInfo& block, int offset)
{
    const EngineParams& panel = block.context.params;

    if (panel.scMode != SidechainMode::trigger || engine.midi.heldCount > 0)
        return;

    startEvent (engine, block, panelTrigger (panel), playheadPosition (block, offset));
}

void handleOnset (Engine& engine, const BlockInfo& block, int offset)
{
    const EngineParams& panel = block.context.params;

    if (! engine.key.onset || panel.scMode != SidechainMode::trigger)
        return;

    const double quantise = quantiseQuarters (panel.scQuantise);
    const int delay = quantise > 0.0 ? samplesToNextLine (block.clock, offset, quantise) : 0;

    if (delay == 0)
        fireOnset (engine, block, offset);
    else
        engine.onsetFireAt = engine.sampleClock + delay;
}

/** Fires what was deferred to this sample: quantised note-ons and onsets, preset key re-fires. */
void runTimers (Engine& engine, const BlockInfo& block, int offset)
{
    MidiState& midi = engine.midi;
    const bool activate = midi.activateAt == engine.sampleClock;
    const bool refire = midi.refireAt == engine.sampleClock;

    if (activate)
        midi.activateAt = -1;

    // A preset key's re-fire waits while a quantised note-on is pending: firing the newest key
    // now would play that note early and then again on its grid line.
    const bool refireNow = refire && midi.activateAt < 0;

    if ((activate || refireNow) && midi.heldCount > 0)
        fireHeldNote (engine, block, offset);

    if (engine.onsetFireAt == engine.sampleClock)
    {
        engine.onsetFireAt = -1;
        fireOnset (engine, block, offset);
    }
}

// ---- Event queue ----------------------------------------------------------

void pushQueued (EventQueue& queue, const QueuedEvent& event)
{
    queue.items[static_cast<std::size_t> (queue.size)] = event;
    ++queue.size;
}

/** Refills the queue with the grid lines and MIDI events that follow previous.end, merged in
    sample order with MIDI first on a tie (so a note-off frees the grid line that shares its
    sample, and a note-on overrides it). Normally the queue takes the rest of the block. When
    it fills up, the stretch ends after the last queued event and the next call carries on,
    so no event is ever dropped. */
SegmentPlan fillQueue (EventQueue& queue, const BlockInfo& block, const SegmentPlan& previous, int numSamples)
{
    const std::span<const MidiEvent> midi = block.context.midi;
    const int start = previous.end;
    SegmentPlan plan = previous;
    queue.size = 0;
    queue.next = 0;

    while (queue.size < eventQueueCapacity)
    {
        const GridLine line = gridLineAt (block.clock, block.gridQuarters, block.swing, plan.nextGridLine);
        const int lineOffset = line.offset < numSamples ? std::max (static_cast<int> (line.offset), start) : numSamples;
        const int midiOffset = plan.nextMidi < midi.size() ? std::clamp (midi[plan.nextMidi].sampleOffset, start, numSamples - 1) : numSamples;

        if (lineOffset >= numSamples && midiOffset >= numSamples)
        {
            plan.end = numSamples;
            return plan;
        }

        if (midiOffset <= lineOffset)
        {
            pushQueued (queue, QueuedEvent { midiOffset, QueuedEventType::midi, StepPosition {}, midi[plan.nextMidi] });
            ++plan.nextMidi;
        }
        else
        {
            pushQueued (queue, QueuedEvent { lineOffset, QueuedEventType::gridLine, line.position, MidiEvent {} });
            ++plan.nextGridLine;
        }
    }

    plan.end = std::min (numSamples, queue.items[static_cast<std::size_t> (eventQueueCapacity - 1)].offset + 1);
    return plan;
}

void dispatchQueue (Engine& engine, const BlockInfo& block, int offset)
{
    EventQueue& queue = engine.queue;

    while (queue.next < queue.size && queue.items[static_cast<std::size_t> (queue.next)].offset <= offset)
    {
        const QueuedEvent queued = queue.items[static_cast<std::size_t> (queue.next)];
        ++queue.next;

        if (queued.type == QueuedEventType::midi)
            handleMidi (engine, block, offset, queued.midi);
        else
            handleGridLine (engine, block, queued.position);
    }
}

// ---- Continuous values ----------------------------------------------------

/** Where the continuous values come from: the preset a held preset key fired, otherwise the panel. */
const EngineParams& continuousSource (const Engine& engine, const ProcessContext& context)
{
    const int slot = engine.event.presetSlot;
    return slot >= 0 && static_cast<std::size_t> (slot) < context.presetBank.size() ? context.presetBank[static_cast<std::size_t> (slot)]
                                                                                   : context.params;
}

/** The filter cutoff `progress` of the way through the event: an exponential glide from Start to End. */
float sweepCutoff (const EngineParams& live, FilterType type, float cutoffScale, float progress)
{
    const float start = std::clamp (live.filterStartHz * cutoffScale, minFilterHz, maxFilterHz);
    const float end = std::clamp (live.filterEndHz * cutoffScale, minFilterHz, maxFilterHz);
    return type == FilterType::off ? start : start * std::pow (end / start, progress);
}

/** Targets for the smoothed values at `progress` through the event. Crush ramps from
    transparent to its setting, the cutoff glides from Start to End and the tape rate falls
    linearly from 1 to (1 - tapeStop). Sidechain modulation always follows the panel: mix
    moves by depth, the cutoff by up to four octaves, crush by up to 14 bits and x64. */
ContinuousValues continuousTargets (const Engine& engine, const EngineParams& panel, float progress)
{
    const EngineParams& live = engine.liveParams;
    const float envelope = engine.key.envelope;
    const float mix = std::clamp (live.mix + modulationAmount (panel, ModTarget::mix, envelope), 0.0f, 1.0f);
    const float duck = panel.scMode == SidechainMode::duck ? 1.0f - envelope : 1.0f;
    const float cutoffScale = static_cast<float> (semitoneRatio (12.0 * static_cast<double> (modulationCutoffOctaves * modulationAmount (panel, ModTarget::filterCutoff, envelope))));
    // Crush ramps across the event toward its setting; the key then pushes it further at once,
    // so it follows the key from the first sample of an event like mix and cutoff do.
    const float crush = modulationAmount (panel, ModTarget::crush, envelope);
    const float crushRateScale = crush == 0.0f ? 1.0f : std::pow (maxCrushRate, crush);
    const float rampedBits = transparentCrushBits + (static_cast<float> (live.crushBits) - transparentCrushBits) * progress;
    const float rampedRate = 1.0f + (static_cast<float> (live.crushRateDivisor) - 1.0f) * progress;
    const float crushBits = std::clamp (rampedBits - modulationCrushBits * crush, minCrushBits, transparentCrushBits);
    const float crushRate = std::clamp (rampedRate * crushRateScale, 1.0f, maxCrushRate);

    return ContinuousValues { mix * engine.event.velocity * duck,
                              std::clamp (live.feedback, 0.0f, maxFeedback),
                              sweepCutoff (live, engine.event.params.filterType, cutoffScale, progress),
                              crushBits,
                              crushRate,
                              (1.0f - engine.event.params.tapeStop * progress) * (1.0f - engine.tapeKeyAmount),
                              engine.midi.wheel,
                              engine.midi.bend * 12.0f };
}

ContinuousValues smoothValues (const ContinuousValues& current, const ContinuousValues& target, float coefficient)
{
    return ContinuousValues { smoothToward (current.wetLevel, target.wetLevel, coefficient),
                              smoothToward (current.feedback, target.feedback, coefficient),
                              smoothToward (current.filterCutoffHz, target.filterCutoffHz, coefficient),
                              smoothToward (current.crushBits, target.crushBits, coefficient),
                              smoothToward (current.crushRate, target.crushRate, coefficient),
                              smoothToward (current.tapeFactor, target.tapeFactor, coefficient),
                              smoothToward (current.wheel, target.wheel, coefficient),
                              smoothToward (current.bendSemitones, target.bendSemitones, coefficient) };
}

// ---- Wet path -------------------------------------------------------------

void resetEffects (Engine& engine)
{
    resetSvf (engine.filterLeft);
    resetSvf (engine.filterRight);
    resetCrusher (engine.crusherLeft);
    resetCrusher (engine.crusherRight);
}

/** Crusher -> filter -> soft clip, at the current smoothed crush and cutoff. */
StereoSample applyEffects (Engine& engine, StereoSample wet)
{
    const ContinuousValues& values = engine.smoothed;
    const int rateDivisor = static_cast<int> (std::lround (values.crushRate));
    const FilterType filterType = engine.event.params.filterType;
    StereoSample out = wet;

    if (values.crushBits < transparentCrushBits || rateDivisor > 1)
    {
        out.left = tickCrusher (engine.crusherLeft, out.left, values.crushBits, rateDivisor);
        out.right = tickCrusher (engine.crusherRight, out.right, values.crushBits, rateDivisor);
    }

    if (filterType != FilterType::off)
    {
        const double cutoff = static_cast<double> (values.filterCutoffHz);
        setSvf (engine.filterLeft, filterType, cutoff, engine.sampleRate);
        setSvf (engine.filterRight, filterType, cutoff, engine.sampleRate);
        out.left = tickSvf (engine.filterLeft, out.left);
        out.right = tickSvf (engine.filterRight, out.right);
    }

    return StereoSample { softClip (out.left), softClip (out.right) };
}

/** Renders every voice and the wet effects. The wet path keeps running for a short tail
    after the last voice so the filter can ring out under a fade instead of being cut; once
    the tail ends the path is idle and returns exact zeros. */
StereoSample renderWet (Engine& engine)
{
    // Tape stop slows every voice. A halted tape is silent, so the level follows the rate
    // down over its last quarter.
    const double tapeFactor = static_cast<double> (engine.smoothed.tapeFactor);
    const double rateScale = tapeFactor * semitoneRatio (static_cast<double> (engine.smoothed.bendSemitones));
    const float tapeGain = static_cast<float> (std::min (1.0, tapeLevelSlope * tapeFactor));
    StereoSample sum { 0.0f, 0.0f };
    int activeVoices = 0;

    for (Voice& voice : engine.voices)
    {
        if (! voice.active)
            continue;

        const StereoSample sample = tickVoice (voice, engine.ring, engine.windows, rateScale);
        sum.left += sample.left;
        sum.right += sample.right;
        ++activeVoices;
    }

    if (activeVoices > 0)
        engine.wetTailRemaining = engine.wetTailSamples;

    if (engine.wetTailRemaining == 0)
        return StereoSample { 0.0f, 0.0f };

    const float tailGain = static_cast<float> (engine.wetTailRemaining) / static_cast<float> (engine.wetTailSamples);
    const StereoSample shaped = applyEffects (engine, StereoSample { sum.left * tapeGain, sum.right * tapeGain });

    if (activeVoices == 0)
        --engine.wetTailRemaining;

    if (engine.wetTailRemaining == 0)
        resetEffects (engine);

    return StereoSample { shaped.left * tailGain, shaped.right * tailGain };
}

// ---- Output ---------------------------------------------------------------

/** out = dry * dryGain + wet * wetLevel, with dryGain = 1 - wetLevel * envelope. Returns the
    input itself when nothing is added, so mix = 0 and an idle engine are bit-exact. */
StereoSample mixOutput (StereoSample dry, StereoSample wet, float wetLevel, float envelope)
{
    const bool wetSilent = wet.left == 0.0f && wet.right == 0.0f;

    if (wetLevel <= 0.0f || (envelope <= 0.0f && wetSilent))
        return dry;

    const float dryGain = 1.0f - wetLevel * envelope;
    return StereoSample { dry.left * dryGain + wet.left * wetLevel, dry.right * dryGain + wet.right * wetLevel };
}

StereoSample crossfadeToDry (StereoSample out, StereoSample dry, float bypassMix)
{
    if (bypassMix <= 0.0f)
        return out;

    if (bypassMix >= 1.0f)
        return dry;

    return StereoSample { out.left + (dry.left - out.left) * bypassMix, out.right + (dry.right - out.right) * bypassMix };
}

float stepBypassMix (float current, bool bypass, float step)
{
    return std::clamp (current + (bypass ? step : -step), 0.0f, 1.0f);
}

DisplayAccumulator accumulateDisplay (const DisplayAccumulator& display, StereoSample captured, StereoSample wet)
{
    return DisplayAccumulator { std::max ({ display.inputPeak, std::abs (captured.left), std::abs (captured.right) }),
                                std::max ({ display.wetPeak, std::abs (wet.left), std::abs (wet.right) }),
                                display.samples + 1 };
}

DisplayFrame makeDisplayFrame (const Engine& engine, const BlockInfo& block, int offset)
{
    const bool eventActive = engine.event.active || engine.envelopePhase > 0.0;
    const int step = block.clock.playing ? playheadPosition (block, offset).stepInBar % block.patternLength : -1;
    const double sliceAgo = (static_cast<double> (engine.ring.writeIndex) - engine.event.sliceStart) / engine.sampleRate;
    const double sliceLength = engine.event.sliceLength / engine.sampleRate;

    return DisplayFrame { engine.display.inputPeak,
                          engine.display.wetPeak,
                          eventActive,
                          step,
                          eventActive ? static_cast<float> (sliceAgo) : 0.0f,
                          eventActive ? static_cast<float> (sliceLength) : 0.0f };
}

void processSample (Engine& engine, const BlockInfo& block, int offset)
{
    const EngineParams& panel = block.context.params;
    const std::size_t index = static_cast<std::size_t> (offset);
    const StereoSample dry { block.audio.left[index], block.audio.right[index] };
    const StereoSample key = block.hasKey ? StereoSample { block.audio.keyLeft[index], block.audio.keyRight[index] } : dry;
    engine.key = tickDetector (engine.detector, 0.5f * (key.left + key.right));

    // While nothing sounds the smoothed values follow their targets directly, so an event
    // always starts at the right level.
    const bool wasIdle = engine.wetTailRemaining == 0 && engine.envelopePhase <= 0.0;

    dispatchQueue (engine, block, offset);
    runTimers (engine, block, offset);
    handleOnset (engine, block, offset);

    engine.tapeKeyAmount = stepTapeKeyAmount (engine.tapeKeyAmount, engine.midi.tapeStopKey, engine.event.lengthSamples);
    const ContinuousValues targets = continuousTargets (engine, panel, eventProgress (engine));
    engine.smoothed = wasIdle ? targets : smoothValues (engine.smoothed, targets, engine.smoothingCoefficient);

    // Write the capture source first, then render: a Live-mode first hit reads this very sample.
    const bool hold = holdEngaged (panel, engine.midi);
    const StereoSample captured = panel.scMode == SidechainMode::capture ? key : dry;

    if (! hold)
        writeRing (engine.ring, captured);

    advanceEvent (engine, block, offset);
    const StereoSample wet = renderWet (engine);

    if (! hold && engine.smoothed.feedback > 0.0f)
        addToNewest (engine.ring, StereoSample { wet.left * engine.smoothed.feedback, wet.right * engine.smoothed.feedback });

    const float envelope = static_cast<float> (raisedCosine (engine.envelopePhase));
    engine.envelopePhase = std::clamp (engine.envelopePhase + engine.envelopeStep, 0.0, 1.0);
    engine.bypassMix = stepBypassMix (engine.bypassMix, panel.bypass, engine.bypassStep);

    const StereoSample mixed = mixOutput (dry, wet, engine.smoothed.wetLevel, envelope);
    const StereoSample listened = panel.scListen ? StereoSample { engine.key.filteredKey, engine.key.filteredKey } : mixed;
    const StereoSample out = crossfadeToDry (listened, dry, engine.bypassMix);

    block.audio.left[index] = out.left;
    block.audio.right[index] = out.right;
    engine.display = accumulateDisplay (engine.display, captured, wet);
    ++engine.sampleClock;
}

} // namespace

void prepare (Engine& engine, double sampleRate, int /* maxBlockSize: nothing in the engine is sized by the block */)
{
    const std::size_t ringLength = std::bit_ceil (static_cast<std::size_t> (std::ceil (ringSeconds * sampleRate)));

    engine.sampleRate = sampleRate;
    engine.smoothingCoefficient = static_cast<float> (1.0 - std::exp (-smoothingTimeConstants / (smoothingSeconds * sampleRate)));
    engine.bypassStep = 1.0f / static_cast<float> (secondsToSamples (bypassFadeSeconds, sampleRate));
    engine.wetTailSamples = secondsToSamples (wetTailSeconds, sampleRate);
    engine.displayInterval = std::max (1, static_cast<int> (std::lround (sampleRate / displayFrameRateHz)));
    engine.ring.left.assign (ringLength, 0.0f);
    engine.ring.right.assign (ringLength, 0.0f);
    engine.ring.mask = static_cast<std::int64_t> (ringLength) - 1;
    engine.windows = makeWindowTables();
    prepareDetector (engine.detector, sampleRate);
    reset (engine);
}

void reset (Engine& engine)
{
    std::fill (engine.ring.left.begin(), engine.ring.left.end(), 0.0f);
    std::fill (engine.ring.right.begin(), engine.ring.right.end(), 0.0f);
    engine.ring.writeIndex = 0;
    engine.voices = {};
    engine.event = Event {};
    engine.queue = EventQueue {};
    engine.clock = ClockState {};
    engine.midi = MidiState {};
    engine.key = DetectorOutput {};
    engine.smoothed = ContinuousValues {};
    engine.sampleClock = 0;
    engine.onsetFireAt = -1;
    engine.envelopePhase = 0.0;
    engine.envelopeStep = 0.0;
    engine.wetTailRemaining = 0;
    engine.bypassMix = 0.0f;
    engine.tapeKeyAmount = 0.0f;
    engine.display = DisplayAccumulator {};
    resetDetector (engine.detector);
    resetEffects (engine);
}

int process (Engine& engine, const ProcessContext& context, AudioBlock audio, std::span<DisplayFrame> displayOut)
{
    const int numSamples = static_cast<int> (audio.left.size());

    if (engine.ring.left.empty() || numSamples == 0)
        return 0;

    const EngineParams& panel = context.params;
    const std::size_t blockLength = audio.left.size();
    const BlockInfo block { context,
                            audio,
                            deriveBlockClock (engine.clock, context.host, engine.sampleRate),
                            audio.keyLeft.size() == blockLength && audio.keyRight.size() == blockLength,
                            std::max (panel.gridQuarters, minGridQuarters),
                            std::clamp (panel.swing, 0.0f, 1.0f),
                            std::clamp (context.pattern.length, 1, maxPatternSteps) };

    // A transport jump, start or stop: fade what is sounding and pick the pattern up at the new position.
    if (block.clock.jumped)
    {
        endEvent (engine, secondsToSamples (jumpFadeSeconds, engine.sampleRate));
        engine.onsetFireAt = -1;

        // A key that is still held keeps playing across the jump: it fires again at the new
        // position (a quantised note-on that is still pending fires on its own grid line).
        if (engine.midi.heldCount > 0 && engine.midi.activateAt < 0)
            fireHeldNote (engine, block, 0);
    }

    if (context.presetJustLoaded)
        endEvent (engine, secondsToSamples (presetFadeSeconds, engine.sampleRate));

    configureDetector (engine.detector, DetectorSettings { panel.scThresholdDb, panel.scSensitivity, panel.scHoldoffMs, panel.scLowCutHz, panel.scHighCutHz });
    engine.liveParams = continuousSource (engine, context);

    SegmentPlan plan { firstGridLineInBlock (block.clock, block.gridQuarters, block.swing), 0, 0 };
    std::size_t frames = 0;

    while (plan.end < numSamples)
    {
        const int start = plan.end;
        plan = fillQueue (engine.queue, block, plan, numSamples);

        for (int offset = start; offset < plan.end; ++offset)
        {
            processSample (engine, block, offset);

            if (engine.display.samples < engine.displayInterval)
                continue;

            // The frame is dropped when the caller's span is full.
            if (frames < displayOut.size())
            {
                displayOut[frames] = makeDisplayFrame (engine, block, offset);
                ++frames;
            }

            engine.display = DisplayAccumulator {};
        }
    }

    engine.clock = advanceClock (block.clock, numSamples);
    return static_cast<int> (frames);
}

} // namespace ratchet
