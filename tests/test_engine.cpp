// Integration tests for the Ratchet engine. Each test drives the public
// prepare()/process() API with synthesised input and checks the rendered audio.

#include "Check.h"

#include "dsp/Engine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <numbers>
#include <vector>

namespace
{

using namespace ratchet;

struct Stereo
{
    std::vector<float> left;
    std::vector<float> right;
};

struct TimedMidi
{
    std::int64_t sample;
    MidiEventType type;
    int number;
    float value;
};

/** One render: transport, settings and everything fed to the engine besides the main input. */
struct Scenario
{
    double sampleRate;
    double bpm;
    EngineParams params;
    Pattern pattern;
    std::vector<TimedMidi> midi;
    std::vector<float> key;                 // empty: no sidechain connected
    std::vector<EngineParams> presetBank;
    std::int64_t tempoChangeSample;         // -1: none
    double tempoChangeBpm;
    std::int64_t jumpSample;                // -1: none
    double jumpToPpq;
    std::int64_t presetLoadSample;          // -1: none; the block starting here reports a preset load
    bool playing;
    int timeSigNumerator;
    int timeSigDenominator;
};

struct RenderResult
{
    Stereo audio;
    int displayFrames;
};

// ---- Builders -------------------------------------------------------------

/** The parameter defaults from the spec's Parameters table. */
EngineParams defaultParams()
{
    EngineParams params {};
    params.gridQuarters = 0.25;
    params.gateQuarters = 1.0;
    params.sliceSync = true;
    params.sliceQuarters = 0.25;
    params.sliceMs = 100.0;
    params.repeats = 4;
    params.curve = 0.0f;
    params.gateLength = 1.0f;
    params.decay = 0.0f;
    params.pitchStep = 0.0f;
    params.scan = 0.0f;
    params.reverseChance = 0.0f;
    params.capture = CaptureMode::retro;
    params.smoothMs = 3.0f;
    params.swing = 0.0f;
    params.mode = EngineMode::hits;
    params.snapKey = std::nullopt;
    params.snapScale = SnapScale::chromatic;
    params.grainSizeMs = 40.0f;
    params.density = 2.0f;
    params.spray = 0.0f;
    params.pitchScatter = 0.0f;
    params.window = GrainWindow::hann;
    params.spread = 0.0f;
    params.scMode = SidechainMode::off;
    params.scThresholdDb = -24.0f;
    params.scSensitivity = 0.5f;
    params.scHoldoffMs = 60.0f;
    params.scLowCutHz = 20.0f;
    params.scHighCutHz = 20000.0f;
    params.scQuantise = QuantiseGrid::off;
    params.scListen = false;
    params.midiQuantise = QuantiseGrid::off;
    params.modTarget1 = ModTarget::none;
    params.modDepth1 = 0.0f;
    params.modTarget2 = ModTarget::none;
    params.modDepth2 = 0.0f;
    params.crushBits = 16;
    params.crushRateDivisor = 1;
    params.filterType = FilterType::off;
    params.filterStartHz = 20000.0f;
    params.filterEndHz = 20000.0f;
    params.tapeStop = 0.0f;
    params.scatter = 0.0f;
    params.feedback = 0.0f;
    params.seed = 0;
    params.hold = false;
    params.mix = 1.0f;
    params.bypass = false;
    return params;
}

Pattern makePattern (int length, const std::vector<int>& onSteps)
{
    Pattern pattern {};
    pattern.length = length;

    for (Step& step : pattern.steps)
        step = Step { false, std::nullopt, std::nullopt, 0, false, 1.0f };

    for (const int index : onSteps)
        pattern.steps[static_cast<std::size_t> (index)].on = true;

    return pattern;
}

std::vector<int> allSteps (int length)
{
    std::vector<int> steps;

    for (int index = 0; index < length; ++index)
        steps.push_back (index);

    return steps;
}

Scenario makeScenario (double sampleRate, double bpm, const std::vector<int>& onSteps)
{
    return Scenario { sampleRate, bpm, defaultParams(), makePattern (16, onSteps), {}, {}, {}, -1, bpm, -1, 0.0, -1, true, 4, 4 };
}

std::int64_t samplesForQuarters (const Scenario& scenario, double quarters)
{
    return std::llround (quarters * scenario.sampleRate * 60.0 / scenario.bpm);
}

Stereo silence (std::int64_t length)
{
    return Stereo { std::vector<float> (static_cast<std::size_t> (length), 0.0f), std::vector<float> (static_cast<std::size_t> (length), 0.0f) };
}

std::vector<float> sineWave (std::int64_t length, double frequency, double amplitude, double sampleRate)
{
    std::vector<float> wave (static_cast<std::size_t> (length));

    for (std::size_t index = 0; index < wave.size(); ++index)
        wave[index] = static_cast<float> (amplitude * std::sin (2.0 * std::numbers::pi * frequency * static_cast<double> (index) / sampleRate));

    return wave;
}

Stereo stereoSine (std::int64_t length, double frequency, double amplitude, double sampleRate)
{
    return Stereo { sineWave (length, frequency, amplitude, sampleRate), sineWave (length, frequency * 1.5, amplitude, sampleRate) };
}

/** Deterministic white noise. */
std::vector<float> noise (std::int64_t length, double amplitude, std::uint32_t seed)
{
    std::vector<float> samples (static_cast<std::size_t> (length));
    std::uint32_t state = seed;

    for (float& sample : samples)
    {
        state = state * 1664525u + 1013904223u;
        sample = static_cast<float> (amplitude * (static_cast<double> (state >> 8) / 8388608.0 - 1.0));
    }

    return samples;
}

// ---- Rendering ------------------------------------------------------------

/** Renders the input through a fresh engine in blocks of blockSize. The transport plays from
    PPQ 0; a tempo change, a jump or a preset load always lands on a block boundary. */
RenderResult render (const Scenario& scenario, const Stereo& input, int blockSize)
{
    const std::unique_ptr<Engine> engine = std::make_unique<Engine>();
    prepare (*engine, scenario.sampleRate, blockSize);

    RenderResult result { input, 0 };
    const std::int64_t total = static_cast<std::int64_t> (input.left.size());
    std::vector<MidiEvent> blockMidi;
    std::array<DisplayFrame, 64> frames {};
    const double barQuarters = 4.0 * static_cast<double> (scenario.timeSigNumerator) / static_cast<double> (scenario.timeSigDenominator);
    double ppq = 0.0;
    double bpm = scenario.bpm;
    std::int64_t position = 0;

    while (position < total)
    {
        if (position == scenario.tempoChangeSample)
            bpm = scenario.tempoChangeBpm;

        if (position == scenario.jumpSample)
            ppq = scenario.jumpToPpq;

        std::int64_t end = std::min (total, position + blockSize);

        for (const std::int64_t boundary : { scenario.tempoChangeSample, scenario.jumpSample, scenario.presetLoadSample })
            if (boundary > position && boundary < end)
                end = boundary;

        const std::size_t start = static_cast<std::size_t> (position);
        const std::size_t length = static_cast<std::size_t> (end - position);
        blockMidi.clear();

        for (const TimedMidi& message : scenario.midi)
            if (message.sample >= position && message.sample < end)
                blockMidi.push_back (MidiEvent { static_cast<int> (message.sample - position), message.type, message.number, message.value });

        const HostTime host { bpm, ppq, std::floor (ppq / barQuarters) * barQuarters, scenario.timeSigNumerator, scenario.timeSigDenominator, scenario.playing };
        const ProcessContext context { scenario.params, scenario.pattern, host, blockMidi, scenario.presetBank, position == scenario.presetLoadSample };
        const bool hasKey = ! scenario.key.empty();
        const AudioBlock audio { std::span<float> (result.audio.left.data() + start, length),
                                 std::span<float> (result.audio.right.data() + start, length),
                                 hasKey ? std::span<const float> (scenario.key.data() + start, length) : std::span<const float> {},
                                 hasKey ? std::span<const float> (scenario.key.data() + start, length) : std::span<const float> {} };

        result.displayFrames += process (*engine, context, audio, frames);
        ppq += static_cast<double> (length) / (scenario.sampleRate * 60.0 / bpm);
        position = end;
    }

    return result;
}

// ---- Measurements ---------------------------------------------------------

bool sameAudio (const Stereo& a, const Stereo& b)
{
    return a.left.size() == b.left.size()
        && std::memcmp (a.left.data(), b.left.data(), a.left.size() * sizeof (float)) == 0
        && std::memcmp (a.right.data(), b.right.data(), a.right.size() * sizeof (float)) == 0;
}

/** True when every sample of [from, to) equals the other signal exactly. */
bool equalInRange (const Stereo& a, const Stereo& b, std::int64_t from, std::int64_t to)
{
    for (std::int64_t index = from; index < to; ++index)
    {
        const std::size_t slot = static_cast<std::size_t> (index);

        if (a.left[slot] != b.left[slot] || a.right[slot] != b.right[slot])
            return false;
    }

    return true;
}

float maxDifference (const Stereo& a, const Stereo& b, std::int64_t from, std::int64_t to)
{
    float largest = 0.0f;

    for (std::int64_t index = from; index < to; ++index)
    {
        const std::size_t slot = static_cast<std::size_t> (index);
        largest = std::max ({ largest, std::abs (a.left[slot] - b.left[slot]), std::abs (a.right[slot] - b.right[slot]) });
    }

    return largest;
}

/** Largest sample-to-sample step: a click shows up as a step far above the signal's own slope. */
float maxStep (const Stereo& audio)
{
    float largest = 0.0f;

    for (std::size_t index = 1; index < audio.left.size(); ++index)
        largest = std::max ({ largest, std::abs (audio.left[index] - audio.left[index - 1]), std::abs (audio.right[index] - audio.right[index - 1]) });

    return largest;
}

float peakLevel (const Stereo& audio)
{
    float largest = 0.0f;

    for (std::size_t index = 0; index < audio.left.size(); ++index)
        largest = std::max ({ largest, std::abs (audio.left[index]), std::abs (audio.right[index]) });

    return largest;
}

bool allFinite (const Stereo& audio)
{
    for (std::size_t index = 0; index < audio.left.size(); ++index)
        if (! std::isfinite (audio.left[index]) || ! std::isfinite (audio.right[index]))
            return false;

    return true;
}

/** Step bound for a sine of the given amplitude played at up to maxRate, crossfaded by
    raised-cosine fades of fadeSamples. Up to three fades can overlap (hit, early fade-out
    and the dry return), each adding at most amplitude * pi / (2 * fade) per sample. */
double clickFreeStepLimit (double frequency, double amplitude, double sampleRate, double maxRate, double fadeSamples)
{
    const double signalSlope = maxRate * 2.0 * std::numbers::pi * frequency * amplitude / sampleRate;
    const double fadeSlope = 3.0 * amplitude * std::numbers::pi / (2.0 * fadeSamples);
    return 1.05 * (signalSlope + fadeSlope);
}

/** Lag in [minLag, maxLag] with the strongest correlation, refined by a parabola through its neighbours. */
double strongestLag (const std::vector<float>& signal, std::int64_t from, std::int64_t length, int minLag, int maxLag)
{
    std::vector<double> correlation;

    for (int lag = minLag - 1; lag <= maxLag + 1; ++lag)
    {
        double sum = 0.0;

        for (std::int64_t index = from; index < from + length; ++index)
            sum += static_cast<double> (signal[static_cast<std::size_t> (index)]) * static_cast<double> (signal[static_cast<std::size_t> (index + lag)]);

        correlation.push_back (sum);
    }

    const std::size_t best = static_cast<std::size_t> (std::max_element (correlation.begin() + 1, correlation.end() - 1) - correlation.begin());
    const double before = correlation[best - 1];
    const double at = correlation[best];
    const double after = correlation[best + 1];
    const double shift = 0.5 * (before - after) / (before - 2.0 * at + after);
    return static_cast<double> (minLag - 1) + static_cast<double> (best) + shift;
}

// ---- Tests ----------------------------------------------------------------

/** Phase 2: an impulse ratchets with every repeat within one sample of the grid. */
void testImpulseOnsets (double sampleRate, int blockSize)
{
    const Scenario scenario = makeScenario (sampleRate, 120.0, { 4 });   // step 4 = beat 2
    const double slice = 0.25 * sampleRate * 60.0 / 120.0;
    const std::int64_t fire = samplesForQuarters (scenario, 1.0);
    const std::int64_t impulseAt = fire - static_cast<std::int64_t> (slice / 2.0);

    Stereo input = silence (samplesForQuarters (scenario, 4.0));
    input.left[static_cast<std::size_t> (impulseAt)] = 1.0f;
    input.right[static_cast<std::size_t> (impulseAt)] = 1.0f;

    const Stereo out = render (scenario, input, blockSize).audio;
    std::vector<std::int64_t> onsets;

    for (std::size_t index = 0; index < out.left.size(); ++index)
        if (std::abs (out.left[index]) > 0.5f)
            onsets.push_back (static_cast<std::int64_t> (index));

    // The dry impulse, then four repeats one slice apart (retro capture, repeats 4, gate 1/4).
    CHECK (onsets.size() == 5);

    for (std::size_t index = 0; index < onsets.size() && index < 5; ++index)
    {
        const double expected = static_cast<double> (impulseAt) + static_cast<double> (index) * slice;
        CHECK (std::abs (static_cast<double> (onsets[index]) - expected) <= 1.0);
    }

    CHECK (sameAudio (Stereo { out.left, out.left }, Stereo { out.left, out.right }));
}

/** Phase 2 and 3: a sine through plain and shaped ratchets has no clicks. */
void testSineIsClickFree()
{
    const double sampleRate = 48000.0;
    const double amplitude = 0.5;
    const double fade = 0.003 * sampleRate;

    Scenario plain = makeScenario (sampleRate, 120.0, { 2, 4, 9, 12 });
    const Stereo input = stereoSine (samplesForQuarters (plain, 8.0), 220.0, amplitude, sampleRate);
    const float plainStep = maxStep (render (plain, input, 480).audio);
    const double plainLimit = clickFreeStepLimit (330.0, amplitude, sampleRate, 1.0, fade);
    std::printf ("  sine, plain ratchet: max step %.4f (limit %.4f)\n", plainStep, plainLimit);
    CHECK (plainStep <= plainLimit);

    // Curve, Live capture, gate length, decay, pitch, reverse and scan together.
    Scenario shaped = plain;
    shaped.params.curve = 0.5f;
    shaped.params.capture = CaptureMode::live;
    shaped.params.gateLength = 0.8f;
    shaped.params.decay = 0.2f;
    shaped.params.pitchStep = 2.0f;
    shaped.params.reverseChance = 0.5f;
    shaped.params.scan = 0.25f;
    shaped.params.spread = 0.5f;
    const float shapedStep = maxStep (render (shaped, input, 480).audio);
    const double shapedLimit = clickFreeStepLimit (330.0, amplitude, sampleRate, std::exp2 (6.0 / 12.0), fade);
    std::printf ("  sine, shaped ratchet: max step %.4f (limit %.4f)\n", shapedStep, shapedLimit);
    CHECK (shapedStep <= shapedLimit);

    // Scan moving faster than the hits arrive asks for audio that is not recorded yet; the
    // slices stop at the newest recorded slice and stay click-free.
    Scenario scanning = plain;
    scanning.params.repeats = 8;
    scanning.params.scan = 1.0f;
    const float scanningStep = maxStep (render (scanning, input, 480).audio);
    std::printf ("  sine, scan ahead of the write head: max step %.4f (limit %.4f)\n", scanningStep, plainLimit);
    CHECK (scanningStep <= plainLimit);

    // A hit longer than its slice wraps inside the slice; the wrap is de-clicked too.
    Scenario wrapping = plain;
    wrapping.params.repeats = 1;
    wrapping.params.sliceQuarters = 0.125;
    const float wrappingStep = maxStep (render (wrapping, input, 480).audio);
    std::printf ("  sine, wrapping slice: max step %.4f (limit %.4f)\n", wrappingStep, plainLimit);
    CHECK (wrappingStep <= plainLimit);

    // Tape stop to a halt under a falling low-pass sweep.
    Scenario tape = plain;
    tape.params.repeats = 1;
    tape.params.sliceQuarters = 1.0;
    tape.params.tapeStop = 1.0f;
    tape.params.filterType = FilterType::lowPass;
    tape.params.filterStartHz = 8000.0f;
    tape.params.filterEndHz = 300.0f;
    const float tapeStep = maxStep (render (tape, input, 480).audio);
    std::printf ("  sine, tape stop and filter sweep: max step %.4f (limit %.4f)\n", tapeStep, plainLimit);
    CHECK (tapeStep <= plainLimit);

    // Grain mode.
    Scenario grains = plain;
    grains.params.mode = EngineMode::grains;
    grains.params.density = 4.0f;
    grains.params.spray = 0.5f;
    grains.params.spread = 0.8f;
    const float grainStep = maxStep (render (grains, input, 480).audio);
    const double grainLimit = clickFreeStepLimit (330.0, 4.0 * amplitude, sampleRate, 1.0, fade);
    std::printf ("  sine, grain cloud: max step %.4f (limit %.4f)\n", grainStep, grainLimit);
    CHECK (grainStep <= grainLimit);
}

/** Phase 2: mix 0% nulls against dry; with no event active the engine is an exact pass-through. */
void testMixZeroAndIdleAreExact()
{
    Scenario busy = makeScenario (48000.0, 120.0, allSteps (16));
    busy.params.mix = 0.0f;
    busy.params.feedback = 0.5f;
    const std::int64_t length = samplesForQuarters (busy, 8.0);
    const Stereo input { noise (length, 0.5, 1u), noise (length, 0.5, 2u) };
    CHECK (sameAudio (render (busy, input, 480).audio, input));

    const Scenario emptyPattern = makeScenario (48000.0, 120.0, {});
    CHECK (sameAudio (render (emptyPattern, input, 480).audio, input));

    // One event on beat 2 of each bar: everything outside it is untouched.
    const Scenario oneStep = makeScenario (48000.0, 120.0, { 4 });
    const Stereo out = render (oneStep, input, 480).audio;
    const std::int64_t fire = samplesForQuarters (oneStep, 1.0);
    const std::int64_t gate = samplesForQuarters (oneStep, 1.0);
    const std::int64_t tail = samplesForQuarters (oneStep, 0.25);
    CHECK (equalInRange (out, input, 0, fire));
    CHECK (maxDifference (out, input, fire, fire + gate) > 0.1f);
    CHECK (equalInRange (out, input, fire + gate + tail, samplesForQuarters (oneStep, 5.0)));
}

/** Phase 3: a tempo change and a loop jump in the middle of an event are click-free. */
void testTempoChangeAndJumpAreClickFree()
{
    const double sampleRate = 48000.0;
    const double amplitude = 0.5;
    const double limit = clickFreeStepLimit (330.0, amplitude, sampleRate, 1.0, 0.003 * sampleRate);

    Scenario tempo = makeScenario (sampleRate, 120.0, { 0, 4, 8, 12 });
    tempo.tempoChangeSample = samplesForQuarters (tempo, 1.0) + 5000;   // inside the event on beat 2
    tempo.tempoChangeBpm = 87.0;
    const Stereo input = stereoSine (samplesForQuarters (tempo, 12.0), 220.0, amplitude, sampleRate);
    const Stereo tempoOut = render (tempo, input, 480).audio;
    const float tempoStep = maxStep (tempoOut);
    std::printf ("  tempo change: max step %.4f (limit %.4f)\n", tempoStep, limit);
    CHECK (tempoStep <= limit);
    CHECK (! sameAudio (tempoOut, input));

    Scenario jump = makeScenario (sampleRate, 120.0, { 0, 4, 8, 12 });
    jump.jumpSample = samplesForQuarters (jump, 5.0) + 7000;            // inside an event, back to bar 1
    jump.jumpToPpq = 0.5;
    const Stereo jumpOut = render (jump, input, 480).audio;
    const float jumpStep = maxStep (jumpOut);
    std::printf ("  loop jump: max step %.4f (limit %.4f)\n", jumpStep, limit);
    CHECK (jumpStep <= limit);

    // The jump ends the event that was sounding: 3 ms later the output is dry again, until
    // the next step of the pattern at its new position (beat 2, half a beat after the jump).
    const std::int64_t settled = jump.jumpSample + static_cast<std::int64_t> (0.03 * sampleRate);
    CHECK (equalInRange (jumpOut, input, settled, jump.jumpSample + samplesForQuarters (jump, 0.5) - 1));
    CHECK (maxDifference (jumpOut, input, jump.jumpSample + samplesForQuarters (jump, 0.5), jump.jumpSample + samplesForQuarters (jump, 1.5)) > 0.1f);
}

Scenario randomisedScenario (EngineMode mode)
{
    Scenario scenario = makeScenario (48000.0, 120.0, allSteps (16));

    for (Step& step : scenario.pattern.steps)
        step.chance = 0.6f;

    scenario.params.mode = mode;
    scenario.params.scatter = 0.7f;
    scenario.params.reverseChance = 0.4f;
    scenario.params.spray = 0.6f;
    scenario.params.pitchScatter = 7.0f;
    scenario.params.spread = 0.8f;
    scenario.params.window = GrainWindow::pluck;
    scenario.params.seed = 17;
    return scenario;
}

/** Phase 6: two renders of the same region are bit-identical, with chance, scatter and grains on. */
void testRendersAreDeterministic()
{
    for (const EngineMode mode : { EngineMode::hits, EngineMode::grains })
    {
        const Scenario scenario = randomisedScenario (mode);
        const std::int64_t length = samplesForQuarters (scenario, 12.0);
        const Stereo input { noise (length, 0.4, 3u), noise (length, 0.4, 4u) };
        const Stereo first = render (scenario, input, 480).audio;
        const Stereo second = render (scenario, input, 480).audio;
        CHECK (sameAudio (first, second));
        CHECK (! sameAudio (first, input));

        // The random draws are really in play: another seed gives another render.
        Scenario reseeded = scenario;
        reseeded.params.seed = 18;
        CHECK (! sameAudio (render (reseeded, input, 480).audio, first));
    }
}

/** Decision 3: the output does not depend on the host block size. */
void testBlockSizeInvariance()
{
    Scenario hits = makeScenario (48000.0, 120.0, { 0, 3, 6, 10, 13 });
    hits.pattern.steps[6].repeats = 8;
    hits.pattern.steps[6].pitchSemitones = 3;
    hits.pattern.steps[10].reverse = true;
    hits.pattern.steps[13].sliceDivision = 15;
    hits.params.curve = 0.5f;
    hits.params.decay = 0.2f;
    hits.params.pitchStep = 1.0f;
    hits.params.scan = 0.25f;
    hits.params.swing = 0.5f;
    hits.params.gateLength = 0.8f;
    hits.params.reverseChance = 0.3f;
    hits.params.scatter = 0.5f;
    hits.params.spread = 0.5f;
    hits.params.feedback = 0.5f;
    hits.params.filterType = FilterType::lowPass;
    hits.params.filterStartHz = 8000.0f;
    hits.params.filterEndHz = 500.0f;
    hits.params.crushBits = 8;
    hits.params.crushRateDivisor = 4;
    hits.params.tapeStop = 0.5f;
    hits.params.midiQuantise = QuantiseGrid::thirtySecond;
    hits.midi = { { 150001, MidiEventType::noteOn, 43, 0.8f },
                  { 151000, MidiEventType::controller, 1, 0.5f },
                  { 152000, MidiEventType::pitchBend, 0, 0.25f },
                  { 170003, MidiEventType::noteOff, 43, 0.0f } };

    Scenario grains = makeScenario (44100.0, 97.0, { 1, 5, 8, 14 });
    grains.params.mode = EngineMode::grains;
    grains.params.density = 4.0f;
    grains.params.spray = 0.6f;
    grains.params.pitchScatter = 5.0f;
    grains.params.reverseChance = 0.5f;
    grains.params.spread = 0.8f;
    grains.params.swing = 0.3f;

    // 120 BPM at 44.1 kHz puts every other 1/16 line on a half sample.
    const Scenario halfSampleGrid = makeScenario (44100.0, 120.0, allSteps (16));

    for (const Scenario& scenario : { hits, grains, halfSampleGrid })
    {
        const std::int64_t length = samplesForQuarters (scenario, 8.0);
        const Stereo input { noise (length, 0.4, 5u), sineWave (length, 196.0, 0.4, scenario.sampleRate) };
        const Stereo small = render (scenario, input, 32).audio;
        const Stereo medium = render (scenario, input, 480).audio;
        const Stereo large = render (scenario, input, 2048).audio;
        const float difference = std::max (maxDifference (small, medium, 0, length), maxDifference (small, large, 0, length));
        std::printf ("  block sizes 32 / 480 / 2048: max difference %g\n", difference);
        CHECK (difference <= 1.0e-5f);
        CHECK (! sameAudio (small, input));
    }
}

/** Phase 7: feedback at 90% with a -6 dBFS input stays under full scale. */
void testFeedbackStaysUnderFullScale()
{
    for (const EngineMode mode : { EngineMode::hits, EngineMode::grains })
    {
        Scenario scenario = makeScenario (48000.0, 120.0, allSteps (16));
        scenario.params.mode = mode;
        scenario.params.feedback = 0.9f;
        scenario.params.density = 8.0f;
        const Stereo input = stereoSine (samplesForQuarters (scenario, 16.0), 110.0, 0.5, 48000.0);
        const Stereo out = render (scenario, input, 480).audio;
        const float peak = peakLevel (out);
        std::printf ("  feedback 90%%: peak %.4f\n", peak);
        CHECK (allFinite (out));
        CHECK (peak < 1.0f);
        CHECK (peak > 0.5f);   // the feedback really built up above the input level
    }
}

/** Phase 6: a held slice key loops its slice and the dry signal returns after note-off. */
void testMidiSliceKey()
{
    Scenario scenario = makeScenario (48000.0, 120.0, allSteps (16));   // the held key overrides the pattern
    const std::int64_t noteOn = 30000;
    const std::int64_t noteOff = 57000;
    const std::int64_t slice = samplesForQuarters (scenario, 0.25);     // note 41 loops a 1/16
    scenario.midi = { { noteOn, MidiEventType::noteOn, 41, 1.0f }, { noteOff, MidiEventType::noteOff, 41, 0.0f } };
    scenario.pattern = makePattern (16, {});

    const std::int64_t length = samplesForQuarters (scenario, 6.0);
    const Stereo input = stereoSine (length, 220.0, 0.5, 48000.0);
    const Stereo out = render (scenario, input, 480).audio;

    CHECK (equalInRange (out, input, 0, noteOn));
    CHECK (maxDifference (out, input, noteOn, noteOff) > 0.1f);

    // Every pass of the loop is the same slice: the output repeats with the slice length.
    bool periodic = true;

    for (std::int64_t index = noteOn + 200; index + slice < noteOff; ++index)
        periodic = periodic && out.left[static_cast<std::size_t> (index)] == out.left[static_cast<std::size_t> (index + slice)];

    CHECK (periodic);

    // Release fades over the Smooth time, then the output is the dry input again.
    CHECK (equalInRange (out, input, noteOff + 1500, length));
    CHECK (maxStep (out) <= clickFreeStepLimit (330.0, 0.5, 48000.0, 1.0, 0.003 * 48000.0));
}

/** A held slice key keeps sounding across a transport jump, and the Tape stop key (note 28)
    acts on the loop that is already sounding: it halts it, and releasing it starts it again. */
void testHeldKeyAcrossJumpAndTapeKey()
{
    const std::int64_t noteOn = 30000;
    const std::int64_t length = 192000;                                  // 8 quarter notes at 120 BPM
    const Stereo input = stereoSine (length, 220.0, 0.5, 48000.0);
    const Stereo nothing = silence (length);

    Scenario jump = makeScenario (48000.0, 120.0, {});
    jump.midi = { { noteOn, MidiEventType::noteOn, 41, 1.0f } };
    jump.jumpSample = 60000;
    jump.jumpToPpq = 0.5;
    const Stereo jumpOut = render (jump, input, 480).audio;
    CHECK (maxDifference (jumpOut, input, jump.jumpSample + 4800, jump.jumpSample + 20000) > 0.1f);

    // One gate length (a quarter note, 24000 samples) after the key goes down the tape has halted.
    const std::int64_t tapeDown = 60000;
    const std::int64_t tapeUp = 110000;
    Scenario tape = makeScenario (48000.0, 120.0, {});
    tape.midi = { { noteOn, MidiEventType::noteOn, 41, 1.0f },
                  { tapeDown, MidiEventType::noteOn, 28, 1.0f },
                  { tapeUp, MidiEventType::noteOff, 28, 0.0f } };
    const Stereo tapeOut = render (tape, input, 480).audio;
    CHECK (maxDifference (tapeOut, nothing, noteOn + 2000, tapeDown) > 0.1f);            // the loop sounds
    CHECK (maxDifference (tapeOut, nothing, tapeDown + 30000, tapeUp) < 0.01f);          // halted: silent
    CHECK (maxDifference (tapeOut, nothing, tapeUp + 30000, tapeUp + 50000) > 0.1f);     // running again
}

/** Phase 4: a burst on the key fires an event in Trigger mode; with no key routed the input keys itself. */
void testSidechainTrigger()
{
    const double sampleRate = 48000.0;
    const std::int64_t burstAt = 30000;
    const std::int64_t burstLength = 2400;
    const std::int64_t latencyAllowance = static_cast<std::int64_t> (0.005 * sampleRate);

    Scenario keyed = makeScenario (sampleRate, 120.0, allSteps (16));   // in Trigger mode onsets replace the pattern
    keyed.params.scMode = SidechainMode::trigger;
    const std::int64_t length = samplesForQuarters (keyed, 6.0);
    const std::int64_t gate = samplesForQuarters (keyed, 1.0);
    const std::vector<float> burst = sineWave (burstLength, 100.0, 0.8, sampleRate);
    keyed.key.assign (static_cast<std::size_t> (length), 0.0f);
    std::copy (burst.begin(), burst.end(), keyed.key.begin() + burstAt);

    const Stereo input = stereoSine (length, 220.0, 0.5, sampleRate);
    const Stereo out = render (keyed, input, 480).audio;
    CHECK (equalInRange (out, input, 0, burstAt));
    CHECK (! equalInRange (out, input, burstAt, burstAt + latencyAllowance));
    CHECK (maxDifference (out, input, burstAt, burstAt + gate) > 0.1f);
    CHECK (equalInRange (out, input, burstAt + gate + gate, length));

    // Quantise: the onset waits for the next 1/16 line.
    Scenario quantised = keyed;
    quantised.params.scQuantise = QuantiseGrid::sixteenth;
    const std::int64_t nextLine = 6 * samplesForQuarters (keyed, 0.25);
    const Stereo quantisedOut = render (quantised, input, 480).audio;
    CHECK (equalInRange (quantisedOut, input, 0, nextLine));
    CHECK (maxDifference (quantisedOut, input, nextLine, nextLine + gate) > 0.1f);

    // Self-key: silence, then a burst on the main input itself.
    Scenario selfKeyed = makeScenario (sampleRate, 120.0, {});
    selfKeyed.params.scMode = SidechainMode::trigger;
    Stereo selfInput = silence (length);
    const std::vector<float> longBurst = sineWave (gate, 100.0, 0.8, sampleRate);
    std::copy (longBurst.begin(), longBurst.end(), selfInput.left.begin() + burstAt);
    std::copy (longBurst.begin(), longBurst.end(), selfInput.right.begin() + burstAt);
    const Stereo selfOut = render (selfKeyed, selfInput, 480).audio;
    CHECK (equalInRange (selfOut, selfInput, 0, burstAt));
    CHECK (maxDifference (selfOut, selfInput, burstAt, burstAt + gate) > 0.1f);
}

/** Phase 5: the buzz of a snapped slice is within 5 cents of the scale note. */
void testPitchSnap()
{
    const double sampleRate = 48000.0;
    Scenario scenario = makeScenario (sampleRate, 120.0, { 4 });
    scenario.params.sliceSync = false;
    scenario.params.sliceMs = 18.0f;                       // 55.6 Hz; the nearest A minor pentatonic note is A1
    scenario.params.repeats = 1;                           // one hit that loops inside the slice
    scenario.params.gateQuarters = 2.0;
    scenario.params.snapKey = 9;
    scenario.params.snapScale = SnapScale::minorPentatonic;

    const std::int64_t length = samplesForQuarters (scenario, 4.0);
    const Stereo input { noise (length, 0.5, 6u), noise (length, 0.5, 7u) };
    const Stereo out = render (scenario, input, 480).audio;

    // Measure ten periods at once: the lag of the strongest correlation near 10 * 48000 / 55.
    const std::int64_t fire = samplesForQuarters (scenario, 1.0);
    const double periods = 10.0;
    const double lag = strongestLag (out.left, fire + 4000, 20000, 8500, 8950);
    const double frequency = sampleRate * periods / lag;
    const double cents = 1200.0 * std::log2 (frequency / 55.0);
    std::printf ("  snapped buzz: %.3f Hz, %+.2f cents from A1\n", frequency, cents);
    CHECK (std::abs (cents) < 5.0);
}

/** Decision 19: one display frame every sampleRate / 100 samples. */
void testDisplayFrames()
{
    const Scenario scenario = makeScenario (48000.0, 120.0, { 4 });
    const Stereo input = stereoSine (48000, 220.0, 0.5, 48000.0);
    CHECK (render (scenario, input, 480).displayFrames == 100);
    CHECK (render (scenario, input, 32).displayFrames == 100);
}

/** Tempo sync: free-run while the transport is stopped, swing and an odd metre. */
void testClockVariants()
{
    const double sampleRate = 48000.0;
    const Scenario base = makeScenario (sampleRate, 120.0, { 4 });
    const std::int64_t gate = samplesForQuarters (base, 1.0);
    const std::int64_t tail = samplesForQuarters (base, 0.25);
    const Stereo input = stereoSine (samplesForQuarters (base, 10.0), 220.0, 0.5, sampleRate);

    // Transport stopped: the internal clock free-runs from zero, so step 4 still fires one beat in.
    Scenario stopped = base;
    stopped.playing = false;
    const Stereo stoppedOut = render (stopped, input, 480).audio;
    CHECK (equalInRange (stoppedOut, input, 0, gate));
    CHECK (maxDifference (stoppedOut, input, gate, gate + gate) > 0.1f);

    // Swing 100% delays every second grid line by a third of a step.
    Scenario swung = makeScenario (sampleRate, 120.0, { 5 });
    swung.params.swing = 1.0f;
    const std::int64_t swungFire = samplesForQuarters (swung, (5.0 + 1.0 / 3.0) * 0.25);
    const Stereo swungOut = render (swung, input, 480).audio;
    CHECK (equalInRange (swungOut, input, 0, swungFire));
    CHECK (! equalInRange (swungOut, input, swungFire, swungFire + 100));

    // 7/8: the pattern wraps on the bar, so step 0 fires at every bar start, 3.5 quarters apart.
    Scenario odd = makeScenario (sampleRate, 120.0, {});
    odd.timeSigNumerator = 7;
    odd.timeSigDenominator = 8;
    odd.pattern = makePattern (14, { 0 });
    const std::int64_t bar = samplesForQuarters (odd, 3.5);
    const Stereo oddOut = render (odd, input, 480).audio;
    CHECK (maxDifference (oddOut, input, 0, gate) > 0.1f);
    CHECK (equalInRange (oddOut, input, gate + tail, bar));
    CHECK (maxDifference (oddOut, input, bar, bar + gate) > 0.1f);
    CHECK (equalInRange (oddOut, input, bar + gate + tail, 2 * bar));
    CHECK (maxDifference (oddOut, input, 2 * bar, 2 * bar + gate) > 0.1f);
}

/** Sidechain Gate, Duck, Modulate, Capture and Key Listen. */
void testSidechainModes()
{
    const double sampleRate = 48000.0;
    const Scenario base = makeScenario (sampleRate, 120.0, allSteps (16));
    const std::int64_t length = samplesForQuarters (base, 8.0);
    const std::int64_t gate = samplesForQuarters (base, 1.0);
    const std::int64_t keyOn = 60000;
    const std::int64_t keyOff = 120000;
    const std::int64_t settle = static_cast<std::int64_t> (0.2 * sampleRate);   // detector release and smoothing
    const Stereo input = stereoSine (length, 220.0, 0.5, sampleRate);

    // A steady key far above the threshold, so the envelope sits at exactly 1 while it is on.
    std::vector<float> keyBurst (static_cast<std::size_t> (length), 0.0f);
    std::fill (keyBurst.begin() + keyOn, keyBurst.begin() + keyOff, 2.0f);

    // Gate: grid events fire only while the key is above the threshold.
    Scenario gated = base;
    gated.params.scMode = SidechainMode::gate;
    gated.key = keyBurst;
    const Stereo gatedOut = render (gated, input, 480).audio;
    CHECK (equalInRange (gatedOut, input, 0, keyOn));
    CHECK (maxDifference (gatedOut, input, keyOn, keyOff) > 0.1f);
    CHECK (equalInRange (gatedOut, input, keyOff + settle + gate + settle, length));

    // Duck: grid events are suppressed while the key is up and the wet level dips with it.
    Scenario ducked = base;
    ducked.params.scMode = SidechainMode::duck;
    ducked.key = keyBurst;
    const Stereo duckedOut = render (ducked, input, 480).audio;
    CHECK (maxDifference (duckedOut, input, 0, keyOn) > 0.1f);
    CHECK (equalInRange (duckedOut, input, keyOn + settle, keyOff));
    CHECK (maxDifference (duckedOut, input, keyOff + settle, length) > 0.1f);

    // Modulate: the envelope at depth -100% on mix takes the wet level to zero.
    Scenario modulated = base;
    modulated.params.scMode = SidechainMode::modulate;
    modulated.params.modTarget1 = ModTarget::mix;
    modulated.params.modDepth1 = -1.0f;
    modulated.key.assign (static_cast<std::size_t> (length), 2.0f);
    CHECK (equalInRange (render (modulated, input, 480).audio, input, settle, length));

    // Modulate on repeats and slice length: evaluated when an event fires.
    Scenario faster = modulated;
    faster.params.modTarget1 = ModTarget::repeats;
    faster.params.modDepth1 = 1.0f;
    faster.params.modTarget2 = ModTarget::sliceLength;
    faster.params.modDepth2 = -1.0f;
    const Stereo fasterOut = render (faster, input, 480).audio;
    const Stereo plainOut = render (base, input, 480).audio;
    CHECK (allFinite (fasterOut));
    CHECK (maxDifference (fasterOut, plainOut, 0, length) > 0.1f);

    // Capture: the ring records the key, so a silent main input still ratchets the keyed audio.
    Scenario captured = makeScenario (sampleRate, 120.0, { 4 });
    captured.params.scMode = SidechainMode::capture;
    captured.key = sineWave (length, 220.0, 0.5, sampleRate);
    const Stereo silent = silence (length);
    const Stereo capturedOut = render (captured, silent, 480).audio;
    CHECK (equalInRange (capturedOut, silent, 0, gate));
    CHECK (maxDifference (capturedOut, silent, gate, gate + gate) > 0.3f);

    // Key Listen: the output is the filtered key; with both cuts at their limits that is the key itself.
    Scenario listening = base;
    listening.params.scListen = true;
    listening.key = noise (length, 0.5, 8u);
    const Stereo listenedOut = render (listening, input, 480).audio;
    CHECK (sameAudio (listenedOut, Stereo { listening.key, listening.key }));
}

/** Bypass, Hold and a preset load. */
void testBypassHoldAndPresetLoad()
{
    const double sampleRate = 48000.0;
    const Scenario base = makeScenario (sampleRate, 120.0, { 4 });
    const std::int64_t fire = samplesForQuarters (base, 1.0);
    const std::int64_t gate = samplesForQuarters (base, 1.0);
    const std::int64_t length = samplesForQuarters (base, 8.0);
    const Stereo input = stereoSine (length, 220.0, 0.5, sampleRate);
    const Stereo nothing = silence (length);

    Scenario bypassed = makeScenario (sampleRate, 120.0, allSteps (16));
    bypassed.params.bypass = true;
    CHECK (sameAudio (render (bypassed, input, 480).audio, input));

    // Hold from the first sample: the ring stays empty, so at mix 100% the event plays silence.
    Scenario held = base;
    held.params.hold = true;
    const Stereo heldOut = render (held, input, 480).audio;
    CHECK (equalInRange (heldOut, input, 0, fire));
    CHECK (equalInRange (heldOut, nothing, fire + 1000, fire + gate - 1000));

    // The sustain pedal and the Hold key (note 24) engage Hold too.
    Scenario pedalled = base;
    pedalled.midi = { { 0, MidiEventType::controller, 64, 1.0f } };
    CHECK (sameAudio (render (pedalled, input, 480).audio, heldOut));
    Scenario keyed = base;
    keyed.midi = { { 0, MidiEventType::noteOn, 24, 1.0f } };
    CHECK (sameAudio (render (keyed, input, 480).audio, heldOut));

    // A preset load in the middle of an event fades it out over 10 ms without a click.
    Scenario loaded = base;
    loaded.presetLoadSample = fire + 5000;
    const Stereo loadedOut = render (loaded, input, 480).audio;
    CHECK (maxDifference (loadedOut, input, fire, loaded.presetLoadSample) > 0.1f);
    CHECK (equalInRange (loadedOut, input, loaded.presetLoadSample + 2000, fire + samplesForQuarters (base, 4.0)));
    CHECK (maxStep (loadedOut) <= clickFreeStepLimit (330.0, 0.5, sampleRate, 1.0, 0.003 * sampleRate));
}

/** MIDI performance: velocity, quantise, the Reverse key and preset keys. */
void testMidiPerformance()
{
    const double sampleRate = 48000.0;
    const Scenario base = makeScenario (sampleRate, 120.0, {});
    const std::int64_t length = samplesForQuarters (base, 6.0);
    const std::int64_t slice = samplesForQuarters (base, 0.25);
    const std::int64_t noteOn = 30000;
    const std::int64_t noteOff = 57000;
    const Stereo input { noise (length, 0.5, 9u), noise (length, 0.5, 10u) };
    const std::vector<float>& in = input.left;

    // Velocity scales the wet level: out = dry * (1 - v) + slice * v, and Retro capture replays the 1/16 before the note.
    Scenario soft = base;
    soft.midi = { { noteOn, MidiEventType::noteOn, 41, 0.5f }, { noteOff, MidiEventType::noteOff, 41, 0.0f } };
    const Stereo softOut = render (soft, input, 480).audio;
    float velocityError = 0.0f;

    for (std::int64_t index = noteOn + 200; index < noteOn + slice - 200; ++index)
    {
        const float expected = 0.5f * in[static_cast<std::size_t> (index)] + 0.5f * in[static_cast<std::size_t> (index - slice)];
        velocityError = std::max (velocityError, std::abs (softOut.left[static_cast<std::size_t> (index)] - expected));
    }

    CHECK (velocityError < 1.0e-6f);

    // The Reverse key (note 26) plays the slice backwards from its end.
    Scenario reversed = base;
    reversed.midi = { { 100, MidiEventType::noteOn, 26, 1.0f }, { noteOn, MidiEventType::noteOn, 41, 1.0f }, { noteOff, MidiEventType::noteOff, 41, 0.0f } };
    const Stereo reversedOut = render (reversed, input, 480).audio;
    bool backwards = true;

    for (std::int64_t offset = 200; offset < slice - 200; ++offset)
        backwards = backwards && reversedOut.left[static_cast<std::size_t> (noteOn + offset)] == in[static_cast<std::size_t> (noteOn - offset)];

    CHECK (backwards);

    // Quantise: a note-on between lines waits for the next 1/16.
    Scenario quantised = base;
    quantised.params.midiQuantise = QuantiseGrid::sixteenth;
    quantised.midi = { { noteOn + 1, MidiEventType::noteOn, 41, 1.0f }, { noteOff, MidiEventType::noteOff, 41, 0.0f } };
    const Stereo quantisedOut = render (quantised, input, 480).audio;
    CHECK (equalInRange (quantisedOut, input, 0, noteOn + slice));
    CHECK (maxDifference (quantisedOut, input, noteOn + slice, noteOn + 2 * slice) > 0.1f);

    // Preset key: note 48 fires preset 1 (two 1/16 repeats across a 1/8 gate) and fires it again
    // every gate length while held. The dry signal stays out across the re-fire.
    Scenario preset = base;
    EngineParams twoRepeats = defaultParams();
    twoRepeats.gateQuarters = 0.5;
    twoRepeats.repeats = 2;
    preset.presetBank = { twoRepeats };
    const std::int64_t presetOn = 24000;
    const std::int64_t presetGate = samplesForQuarters (preset, 0.5);
    const std::int64_t presetOff = presetOn + 3 * presetGate + 3000;
    preset.midi = { { presetOn, MidiEventType::noteOn, 48, 1.0f }, { presetOff, MidiEventType::noteOff, 48, 0.0f } };
    const Stereo presetOut = render (preset, input, 480).audio;

    for (int pass = 0; pass < 3; ++pass)
    {
        const std::int64_t start = presetOn + pass * presetGate;
        const std::size_t firstHit = static_cast<std::size_t> (start + slice / 2);
        const std::size_t secondHit = static_cast<std::size_t> (start + slice + slice / 2);
        CHECK (presetOut.left[firstHit] == in[firstHit - static_cast<std::size_t> (slice)]);
        CHECK (presetOut.left[secondHit] == in[secondHit - static_cast<std::size_t> (2 * slice)]);
    }

    const std::size_t refire = static_cast<std::size_t> (presetOn + presetGate);
    CHECK (std::abs (in[refire]) > 0.01f);
    CHECK (std::abs (presetOut.left[refire]) < 1.0e-3f);
    CHECK (equalInRange (presetOut, input, 0, presetOn));
    CHECK (equalInRange (presetOut, input, presetOff + 1500, length));

    // A preset key without a preset stays dry.
    Scenario missing = preset;
    missing.midi = { { presetOn, MidiEventType::noteOn, 50, 1.0f }, { presetOff, MidiEventType::noteOff, 50, 0.0f } };
    CHECK (sameAudio (render (missing, input, 480).audio, input));
}

/** At mix 100% an event replaces the dry signal, so pattern events that follow each other
    directly leave no gap for it. 44.1 kHz puts every other 1/16 line on a half sample. */
void testBackToBackEvents()
{
    for (const double sampleRate : { 48000.0, 44100.0 })
    {
        Scenario scenario = makeScenario (sampleRate, 120.0, allSteps (16));
        scenario.params.gateQuarters = 0.25;   // each event ends where the next one starts
        const std::int64_t length = samplesForQuarters (scenario, 4.0);
        const Stereo input { noise (length, 0.5, 11u), noise (length, 0.5, 12u) };
        const Stereo out = render (scenario, input, 480).audio;
        float leak = 0.0f;

        for (int line = 1; line < 16; ++line)
        {
            const std::size_t boundary = static_cast<std::size_t> (samplesForQuarters (scenario, 0.25 * line));
            leak = std::max ({ leak, std::abs (out.left[boundary - 1]), std::abs (out.left[boundary]) });
        }

        std::printf ("  dry level at the event boundaries: %g\n", leak);
        CHECK (leak < 0.01f);
        CHECK (peakLevel (out) > 0.3f);
    }
}

/** A burst of very short notes overruns the 32-voice pool and the 64-entry event queue.
    Nothing is lost: the render stays finite, ends dry and still ignores the block size. */
void testVoiceAndQueueOverflow()
{
    Scenario scenario = makeScenario (48000.0, 120.0, {});
    scenario.params.smoothMs = 20.0f;
    const std::int64_t burstStart = 20000;
    const int notes = 400;

    for (int index = 0; index < notes; ++index)
    {
        const std::int64_t sample = burstStart + index * 16;
        scenario.midi.push_back ({ sample, MidiEventType::noteOn, 36 + index % 12, 1.0f });
        scenario.midi.push_back ({ sample + 8, MidiEventType::noteOff, 36 + index % 12, 0.0f });
    }

    const std::int64_t length = samplesForQuarters (scenario, 4.0);
    const std::int64_t burstEnd = burstStart + notes * 16;
    const Stereo input = stereoSine (length, 220.0, 0.5, 48000.0);
    const Stereo small = render (scenario, input, 32).audio;
    const Stereo large = render (scenario, input, 2048).audio;
    CHECK (allFinite (small));
    CHECK (maxDifference (small, input, burstStart, burstEnd) > 0.1f);
    CHECK (equalInRange (small, input, burstEnd + 4000, length));
    CHECK (sameAudio (small, large));
}

} // namespace

int main()
{
    std::printf ("impulse onsets\n");

    for (const double sampleRate : { 44100.0, 96000.0 })
        for (const int blockSize : { 32, 480, 2048 })
            testImpulseOnsets (sampleRate, blockSize);

    std::printf ("sine is click-free\n");
    testSineIsClickFree();
    std::printf ("mix 0 and idle are exact\n");
    testMixZeroAndIdleAreExact();
    std::printf ("tempo change and loop jump\n");
    testTempoChangeAndJumpAreClickFree();
    std::printf ("determinism\n");
    testRendersAreDeterministic();
    std::printf ("block-size invariance\n");
    testBlockSizeInvariance();
    std::printf ("feedback\n");
    testFeedbackStaysUnderFullScale();
    std::printf ("MIDI slice key\n");
    testMidiSliceKey();
    std::printf ("held key across a jump, tape stop key\n");
    testHeldKeyAcrossJumpAndTapeKey();
    std::printf ("sidechain trigger\n");
    testSidechainTrigger();
    std::printf ("pitch snap\n");
    testPitchSnap();
    std::printf ("display frames\n");
    testDisplayFrames();
    std::printf ("clock variants\n");
    testClockVariants();
    std::printf ("sidechain modes\n");
    testSidechainModes();
    std::printf ("bypass, hold and preset load\n");
    testBypassHoldAndPresetLoad();
    std::printf ("MIDI performance\n");
    testMidiPerformance();
    std::printf ("back-to-back events\n");
    testBackToBackEvents();
    std::printf ("voice and queue overflow\n");
    testVoiceAndQueueOverflow();

    std::printf ("test_engine: %d failed check(s)\n", ratchet_test::failures());
    return ratchet_test::failures();
}
