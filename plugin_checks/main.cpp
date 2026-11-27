// ratchet_plugin_check: the spec's factory-preset acceptance test, run headless.
// For every factory preset: it loads, its state survives save and reload unchanged, a
// render of a kick on every beat over quiet noise (peaking under -6 dBFS) at 48 kHz / 512 /
// 120 BPM stays finite and within full scale, two renders from fresh instances are
// bit-identical, and the preset audibly changes the signal (MIDI Keys instead stays exactly
// dry, because nothing plays it). Also checks the mono layout and that corrupt state data
// leaves the current state untouched. Exits non-zero on any failure.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string_view>
#include <vector>

#include <juce_audio_utils/juce_audio_utils.h>

#include "PluginProcessor.h"

namespace
{

constexpr double renderSampleRate = 48000.0;
constexpr int blockSize = 512;
constexpr double tempoBpm = 120.0;
constexpr int beatsPerBar = 4;
constexpr int barsToRender = 4;
constexpr float noiseAmplitude = 0.03f;  // below the default sidechain threshold, so the input has gaps between kicks
constexpr float kickAmplitude = 0.45f;   // kick + noise peaks under 0.5 (-6 dBFS)
constexpr double kickFrequencyHz = 60.0;
constexpr double kickDecaySeconds = 0.04;
constexpr juce::int64 noiseSeed = 1234;
constexpr int midiKeysPresetIndex = 15;  // the one preset that stays dry until a MIDI note arrives
constexpr int riserPresetIndex = 5;      // has a filter sweep starting at 200 Hz, so the filter runs
constexpr int editsWhileSuspended = 10;  // pattern edits made while the audio thread is not running
constexpr float audibleDifference = 1.0e-3f;
constexpr int minChangedSamples = 1000;

/** A decaying 60 Hz burst on every beat: transients for the sidechain presets to key from. */
float kickSample (int sampleIndex)
{
    const int samplesPerBeat = static_cast<int> (60.0 / tempoBpm * renderSampleRate);
    const double seconds = static_cast<double> (sampleIndex % samplesPerBeat) / renderSampleRate;
    return kickAmplitude * static_cast<float> (std::exp (-seconds / kickDecaySeconds)
                                               * std::sin (juce::MathConstants<double>::twoPi * kickFrequencyHz * seconds));
}

/** A playing transport at a fixed tempo in 4/4, positioned by the caller before each block. */
class FakePlayHead final : public juce::AudioPlayHead
{
public:
    juce::int64 samplePosition = 0;

    juce::Optional<PositionInfo> getPosition() const override
    {
        const double ppq = static_cast<double> (samplePosition) * tempoBpm / (60.0 * renderSampleRate);

        PositionInfo info;
        info.setBpm (tempoBpm);
        info.setTimeSignature (TimeSignature { beatsPerBar, 4 });
        info.setPpqPosition (ppq);
        info.setPpqPositionOfLastBarStart (std::floor (ppq / beatsPerBar) * beatsPerBar);
        info.setTimeInSamples (samplePosition);
        info.setIsPlaying (true);
        return info;
    }
};

struct RenderResult
{
    bool prepared;
    std::vector<float> samples;   // the processed output
    std::vector<float> dry;       // the input, in the same order
};

juce::AudioProcessor::BusesLayout monoLayout()
{
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (juce::AudioChannelSet::mono());
    layout.inputBuses.add (juce::AudioChannelSet::disabled());
    layout.outputBuses.add (juce::AudioChannelSet::mono());
    return layout;
}

/** The saved state of a factory preset. */
juce::MemoryBlock presetState (int presetIndex)
{
    RatchetProcessor processor;
    processor.loadPreset (presetIndex);
    juce::MemoryBlock state;
    processor.getStateInformation (state);
    return state;
}

/** Renders barsToRender bars of kicks over seeded noise through a processor that is already prepared. */
RenderResult renderPrepared (RatchetProcessor& processor)
{
    FakePlayHead playHead;
    processor.setPlayHead (&playHead);

    const int numChannels = processor.getTotalNumInputChannels();
    const int totalSamples = static_cast<int> (barsToRender * beatsPerBar * 60.0 / tempoBpm * renderSampleRate);
    juce::AudioBuffer<float> buffer (numChannels, blockSize);
    juce::MidiBuffer midi;
    juce::Random random (noiseSeed);
    std::vector<float> output;
    std::vector<float> dry;
    output.reserve (static_cast<std::size_t> (totalSamples * numChannels));
    dry.reserve (static_cast<std::size_t> (totalSamples * numChannels));

    for (int start = 0; start < totalSamples; start += blockSize)
    {
        for (int channel = 0; channel < numChannels; ++channel)
            for (int i = 0; i < blockSize; ++i)
                buffer.setSample (channel, i, kickSample (start + i) + noiseAmplitude * (2.0f * random.nextFloat() - 1.0f));

        for (int channel = 0; channel < numChannels; ++channel)
            dry.insert (dry.end(), buffer.getReadPointer (channel), buffer.getReadPointer (channel) + blockSize);

        playHead.samplePosition = start;
        processor.processBlock (buffer, midi);

        for (int channel = 0; channel < numChannels; ++channel)
            output.insert (output.end(), buffer.getReadPointer (channel), buffer.getReadPointer (channel) + blockSize);
    }

    processor.setPlayHead (nullptr);
    return { true, output, dry };
}

/** Renders through a fresh processor restored from the given state, with the given bus
    layout. prepared is false when the layout was refused. */
RenderResult render (const juce::MemoryBlock& state, const juce::AudioProcessor::BusesLayout& layout)
{
    RatchetProcessor processor;

    if (! processor.setBusesLayout (layout))
        return { false, {}, {} };

    processor.setRateAndBufferSizeDetails (renderSampleRate, blockSize);
    processor.prepareToPlay (renderSampleRate, blockSize);
    processor.setStateInformation (state.getData(), static_cast<int> (state.getSize()));

    const RenderResult result = renderPrepared (processor);
    processor.releaseResources();
    return result;
}

/** Overwrites the bytes that follow the first occurrence of marker in the saved state with
    replacement. False when the marker is not there. */
bool overwriteAfter (juce::MemoryBlock& state, std::string_view marker, std::string_view replacement)
{
    char* const begin = static_cast<char*> (state.getData());
    char* const end = begin + state.getSize();
    char* const found = std::search (begin, end, marker.begin(), marker.end());

    if (end - found < static_cast<std::ptrdiff_t> (marker.size() + replacement.size()))
        return false;

    std::copy (replacement.begin(), replacement.end(), found + marker.size());
    return true;
}

/** Empty when the preset audibly changed the signal, else the problem. */
juce::String checkChangesSignal (const RenderResult& result)
{
    int changed = 0;

    for (std::size_t i = 0; i < result.samples.size(); ++i)
        if (std::abs (result.samples[i] - result.dry[i]) > audibleDifference)
            ++changed;

    return changed >= minChangedSamples ? juce::String()
                                        : "the preset left the signal unchanged (" + juce::String (changed) + " samples differ)";
}

/** Empty when the output equals the input exactly, else the problem. */
juce::String checkLeavesSignalUntouched (const RenderResult& result)
{
    return result.samples == result.dry ? juce::String() : "the output differs from the input although nothing triggers the preset";
}

/** Empty when the render is finite and within full scale, else the problem. */
juce::String checkLevels (const std::vector<float>& samples)
{
    float peak = 0.0f;

    for (const float sample : samples)
    {
        if (! std::isfinite (sample))
            return "output is not finite";

        peak = std::max (peak, std::abs (sample));
    }

    return peak <= 1.0f ? juce::String() : "output peak " + juce::String (peak, 4) + " exceeds 1.0";
}

juce::MemoryBlock stateOf (RatchetProcessor& processor)
{
    juce::MemoryBlock block;
    processor.getStateInformation (block);
    return block;
}

/** Empty when the preset loads and its state round-trips unchanged, else the problem. */
juce::String checkLoadAndRoundTrip (int presetIndex)
{
    RatchetProcessor processor;
    processor.loadPreset (presetIndex);

    if (processor.getCurrentPresetIndex() != presetIndex)
        return "loadPreset did not select the preset";

    const juce::MemoryBlock saved = stateOf (processor);
    processor.setStateInformation (saved.getData(), static_cast<int> (saved.getSize()));
    const juce::MemoryBlock reloaded = stateOf (processor);

    return saved == reloaded ? juce::String() : "state changed after save and reload";
}

juce::String checkPreset (int presetIndex, const juce::AudioProcessor::BusesLayout& stereo)
{
    if (const juce::String problem = checkLoadAndRoundTrip (presetIndex); problem.isNotEmpty())
        return problem;

    const juce::MemoryBlock state = presetState (presetIndex);
    const RenderResult first = render (state, stereo);
    const RenderResult second = render (state, stereo);

    if (! first.prepared || ! second.prepared)
        return "stereo layout refused";

    if (const juce::String problem = checkLevels (first.samples); problem.isNotEmpty())
        return problem;

    if (first.samples != second.samples)
        return "two renders differ";

    return presetIndex == midiKeysPresetIndex ? checkLeavesSignalUntouched (first) : checkChangesSignal (first);
}

juce::String checkMonoLayout()
{
    const RenderResult result = render (presetState (0), monoLayout());
    return result.prepared ? checkLevels (result.samples) : "mono layout refused";
}

/** Empty when a state whose filter frequency was damaged to a negative number still renders
    finite audio, else the problem. JUCE snaps a stored value into the parameter's range when
    it is applied; without that, a negative value on a log-skewed parameter would become NaN. */
juce::String checkOutOfRangeStateIsHarmless (const juce::AudioProcessor::BusesLayout& stereo)
{
    juce::MemoryBlock state = presetState (riserPresetIndex);

    if (! overwriteAfter (state, "filterStart=\"", "-2"))   // "200..." becomes "-20..."
        return "the saved state holds no filterStart attribute to damage";

    const RenderResult result = render (state, stereo);
    return result.prepared ? checkLevels (result.samples) : "stereo layout refused";
}

/** Empty when the audio thread plays the newest of many pattern edits made while it was not
    running, else the problem. Every edit before the last leaves the pattern empty, so the
    render only changes the signal if the last edit arrived. */
juce::String checkNewestPatternWins()
{
    RatchetProcessor processor;
    processor.setRateAndBufferSizeDetails (renderSampleRate, blockSize);
    processor.prepareToPlay (renderSampleRate, blockSize);
    processor.loadPreset (midiKeysPresetIndex);   // empty pattern, default panel

    ratchet::Pattern pattern = processor.getPattern();

    for (int length = 1; length < editsWhileSuspended; ++length)
    {
        pattern.length = length;   // a distinct edit that still fires nothing
        processor.setPattern (pattern);
    }

    pattern.length = 16;

    for (std::size_t step = 0; step < 16; ++step)
        pattern.steps[step].on = true;

    processor.setPattern (pattern);

    const RenderResult result = renderPrepared (processor);
    processor.releaseResources();
    return checkChangesSignal (result);
}

/** Empty when settings saved from a preset that is no longer in the list keep that preset's
    name through load and save, else the problem. */
juce::String checkUnlistedPresetNameIsKept()
{
    juce::MemoryBlock state = presetState (riserPresetIndex);

    if (! overwriteAfter (state, "presetName=\"Ri", "z"))   // "Riser" becomes "Rizer", which no list holds
        return "the saved state holds no presetName=\"Riser\" attribute to rename";

    RatchetProcessor processor;
    processor.setStateInformation (state.getData(), static_cast<int> (state.getSize()));

    if (processor.getCurrentPresetIndex() != -1)
        return "a preset name missing from the list selected list entry " + juce::String (processor.getCurrentPresetIndex());

    if (processor.getCurrentPresetName() != "Rizer")
        return "the current preset name is '" + processor.getCurrentPresetName() + "', expected 'Rizer'";

    juce::MemoryBlock saved;
    processor.getStateInformation (saved);
    return saved == state ? juce::String() : "the state did not save back unchanged";
}

juce::String checkCorruptStateIsRejected()
{
    RatchetProcessor processor;
    processor.loadPreset (1);
    const juce::MemoryBlock before = stateOf (processor);

    const char garbage[] = "not a Ratchet state";
    processor.setStateInformation (garbage, static_cast<int> (sizeof (garbage)));

    juce::MemoryBlock truncated = before;
    truncated.setSize (before.getSize() / 2);
    processor.setStateInformation (truncated.getData(), static_cast<int> (truncated.getSize()));

    return stateOf (processor) == before ? juce::String() : "corrupt data changed the state";
}

int report (const juce::String& name, const juce::String& problem)
{
    std::printf ("%-5s %s%s\n", problem.isEmpty() ? "PASS" : "FAIL", name.toRawUTF8(),
                 problem.isEmpty() ? "" : (" - " + problem).toRawUTF8());
    return problem.isEmpty() ? 0 : 1;
}

} // namespace

int main()
{
    const juce::ScopedJuceInitialiser_GUI juceInitialiser;

    const RatchetProcessor reference;
    const juce::StringArray names = reference.getPresetNames();
    const juce::AudioProcessor::BusesLayout stereo = reference.getBusesLayout();
    int failures = 0;

    if (reference.getNumFactoryPresets() != ratchet::numPresetSlots)
        failures += report ("factory bank size", "expected " + juce::String (ratchet::numPresetSlots) + " presets, got "
                                                     + juce::String (reference.getNumFactoryPresets()));

    for (int i = 0; i < reference.getNumFactoryPresets(); ++i)
        failures += report ("preset " + juce::String (i + 1).paddedLeft ('0', 2) + " " + names[i], checkPreset (i, stereo));

    failures += report ("mono layout", checkMonoLayout());
    failures += report ("corrupt state rejected", checkCorruptStateIsRejected());
    failures += report ("out-of-range state stays finite", checkOutOfRangeStateIsHarmless (stereo));
    failures += report ("newest pattern edit wins", checkNewestPatternWins());
    failures += report ("unlisted preset name is kept", checkUnlistedPresetNameIsKept());

    std::printf ("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
