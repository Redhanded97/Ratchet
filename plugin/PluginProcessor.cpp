#include "PluginProcessor.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "FactoryPresets.h"
#include "PluginEditor.h"
#include "PresetFiles.h"

namespace
{

/** Transport assumed until the host reports one. */
constexpr ratchet::HostTime initialHostTime { .bpm = 120.0, .ppqPosition = 0.0, .ppqLastBarStart = 0.0,
                                              .timeSigNumerator = 4, .timeSigDenominator = 4, .playing = false };

std::array<juce::RangedAudioParameter*, shell::numParameters> findParameters (const juce::AudioProcessorValueTreeState& state)
{
    std::array<juce::RangedAudioParameter*, shell::numParameters> result {};

    for (std::size_t i = 0; i < shell::numParameters; ++i)
    {
        result[i] = state.getParameter (shell::parameterId (static_cast<shell::ParamIndex> (i)));

        if (result[i] == nullptr)
            throw std::logic_error (std::string ("Parameter '") + shell::parameterId (static_cast<shell::ParamIndex> (i))
                                    + "' is not in the parameter layout");
    }

    return result;
}

std::array<std::atomic<float>*, shell::numParameters> findRawValues (const juce::AudioProcessorValueTreeState& state)
{
    std::array<std::atomic<float>*, shell::numParameters> result {};

    for (std::size_t i = 0; i < shell::numParameters; ++i)
    {
        result[i] = state.getRawParameterValue (shell::parameterId (static_cast<shell::ParamIndex> (i)));

        if (result[i] == nullptr)
            throw std::logic_error (std::string ("Parameter '") + shell::parameterId (static_cast<shell::ParamIndex> (i))
                                    + "' is not in the parameter layout");
    }

    return result;
}

/** Host transport for the first sample of a block. Every field the host leaves out keeps
    its last known value, as do non-finite positions and non-positive or non-finite tempos
    and time signatures. */
ratchet::HostTime mergeHostTime (const juce::Optional<juce::AudioPlayHead::PositionInfo>& position, const ratchet::HostTime& last)
{
    if (! position.hasValue())
        return last;

    const juce::Optional<double> bpm = position->getBpm();
    const juce::Optional<double> ppq = position->getPpqPosition();
    const juce::Optional<double> barStart = position->getPpqPositionOfLastBarStart();
    const juce::Optional<juce::AudioPlayHead::TimeSignature> signature = position->getTimeSignature();
    const bool signatureValid = signature.hasValue() && signature->numerator > 0 && signature->denominator > 0;

    return { .bpm = bpm.hasValue() && std::isfinite (*bpm) && *bpm > 0.0 ? *bpm : last.bpm,
             .ppqPosition = ppq.hasValue() && std::isfinite (*ppq) ? *ppq : last.ppqPosition,
             .ppqLastBarStart = barStart.hasValue() && std::isfinite (*barStart) ? *barStart : last.ppqLastBarStart,
             .timeSigNumerator = signatureValid ? signature->numerator : last.timeSigNumerator,
             .timeSigDenominator = signatureValid ? signature->denominator : last.timeSigDenominator,
             .playing = position->getIsPlaying() };
}

/** Transport at a sample offset inside the block: the PPQ position moves on while playing. */
ratchet::HostTime advanceHostTime (const ratchet::HostTime& blockStart, int offsetSamples, double sampleRate)
{
    ratchet::HostTime time = blockStart;

    if (blockStart.playing)
        time.ppqPosition += static_cast<double> (offsetSamples) * blockStart.bpm / (60.0 * sampleRate);

    return time;
}

float pitchBendValue (int wheelValue)
{
    constexpr int centre = 8192;
    const int offset = wheelValue - centre;
    return static_cast<float> (offset) / static_cast<float> (offset < 0 ? centre : centre - 1);
}

/** Converts the note, controller and pitch-bend messages in [startSample, endSample) to
    engine events with offsets relative to startSample. Returns how many were written;
    events beyond destination's capacity are dropped. Real-time safe. */
int collectMidiEvents (const juce::MidiBuffer& midi, int startSample, int endSample, int chunkLength,
                       std::span<ratchet::MidiEvent> destination)
{
    std::size_t count = 0;

    for (auto it = midi.findNextSamplePosition (startSample); it != midi.cend() && count < destination.size(); ++it)
    {
        const juce::MidiMessageMetadata meta = *it;

        if (meta.samplePosition >= endSample)
            break;

        // Notes, controllers and pitch bend are at most 3 bytes. Longer messages (SysEx) are
        // skipped before a MidiMessage is built, because that would allocate for them.
        if (meta.numBytes > 3)
            continue;

        const juce::MidiMessage message = meta.getMessage();
        const int offset = std::min (meta.samplePosition - startSample, chunkLength - 1);

        if (message.isNoteOn())
            destination[count++] = { offset, ratchet::MidiEventType::noteOn, message.getNoteNumber(), message.getFloatVelocity() };
        else if (message.isNoteOff())
            destination[count++] = { offset, ratchet::MidiEventType::noteOff, message.getNoteNumber(), 0.0f };
        else if (message.isController())
            destination[count++] = { offset, ratchet::MidiEventType::controller, message.getControllerNumber(),
                                     static_cast<float> (message.getControllerValue()) / 127.0f };
        else if (message.isPitchWheel())
            destination[count++] = { offset, ratchet::MidiEventType::pitchBend, 0, pitchBendValue (message.getPitchWheelValue()) };
    }

    return static_cast<int> (count);
}

int displayFramesPerChunk (double sampleRate, int blockSize)
{
    return static_cast<int> (std::ceil (static_cast<double> (blockSize) * ratchet::displayFrameRateHz / sampleRate)) + 1;
}

/** Writes a structured log line for state or preset data that was rejected. */
void logRejectedState (const juce::String& operation, const juce::String& reason, const juce::String& source)
{
    juce::Logger::writeToLog ("Ratchet: event=" + operation + " outcome=rejected keptCurrentState=true source=\"" + source
                              + "\" reason=\"" + reason + "\"");
}

} // namespace

//==============================================================================
RatchetProcessor::RatchetProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      parameters (*this, nullptr, "Ratchet", shell::createParameterLayout()),
      parameterObjects (findParameters (parameters)),
      rawParameterValues (findRawValues (parameters)),
      factoryPresets (shell::makeFactoryPresets (shell::defaultParameterValues())),
      presetBank (shell::makePresetBank (factoryPresets)),
      pattern (factoryPresets.front().pattern),
      userPresetNames (shell::listUserPresetNames()),
      audioPattern (pattern),
      lastHostTime (initialHostTime)
{
}

RatchetProcessor::~RatchetProcessor() = default;

//==============================================================================
// Editor API

juce::AudioProcessorValueTreeState& RatchetProcessor::getValueTreeState() noexcept { return parameters; }

ratchet::Pattern RatchetProcessor::getPattern() const
{
    const juce::ScopedLock lock (messageStateLock);
    return pattern;
}

void RatchetProcessor::setPattern (const ratchet::Pattern& newPattern)
{
    if (const juce::Result valid = shell::validatePattern (newPattern); valid.failed())
    {
        jassertfalse;
        juce::Logger::writeToLog ("Ratchet: event=setPattern outcome=rejected reason=\"" + valid.getErrorMessage() + "\"");
        return;
    }

    storePattern (newPattern);
    sendChangeMessage();
}

int RatchetProcessor::popDisplayFrames (std::span<ratchet::DisplayFrame> destination)
{
    const auto scope = displayFifo.read (static_cast<int> (destination.size()));
    std::size_t written = 0;
    scope.forEach ([&] (int slot) { destination[written++] = displaySlots[static_cast<std::size_t> (slot)]; });
    return static_cast<int> (written);
}

juce::StringArray RatchetProcessor::getPresetNames() const
{
    juce::StringArray names;

    for (const shell::PluginState& preset : factoryPresets)
        names.add (preset.presetName);

    const juce::ScopedLock lock (messageStateLock);
    names.addArray (userPresetNames);
    return names;
}

int RatchetProcessor::getNumFactoryPresets() const { return static_cast<int> (factoryPresets.size()); }

int RatchetProcessor::getCurrentPresetIndex() const { return currentPresetIndex.load(); }

juce::String RatchetProcessor::getCurrentPresetName() const
{
    const int index = currentPresetIndex.load();

    if (index >= 0)
        return getPresetName (index);

    const juce::ScopedLock lock (messageStateLock);
    return unlistedPresetName;
}

void RatchetProcessor::loadPreset (int presetIndex)
{
    const shell::StateReadResult stored = readPresetState (presetIndex);

    if (const auto* error = std::get_if<shell::StateError> (&stored))
    {
        logRejectedState ("loadPreset", error->reason, "preset index " + juce::String (presetIndex));
        return;
    }

    const auto& preset = std::get<shell::PluginState> (stored);
    const float currentBypass = rawParameterValues[shell::slot (shell::ParamIndex::bypass)]->load();

    currentPresetIndex = presetIndex;
    applyState ({ .values = shell::withParameterValue (preset.values, shell::ParamIndex::bypass, currentBypass),
                  .pattern = preset.pattern,
                  .presetName = getPresetName (presetIndex) });
    updateHostDisplay (ChangeDetails().withProgramChanged (true));
}

juce::Result RatchetProcessor::saveUserPreset (const juce::String& presetName)
{
    if (const juce::Result valid = shell::validatePresetName (presetName); valid.failed())
        return valid;

    for (const shell::PluginState& preset : factoryPresets)
        if (preset.presetName.equalsIgnoreCase (presetName))
            return juce::Result::fail ("'" + presetName + "' is a factory preset name. Choose another name.");

    const juce::File file = shell::userPresetFile (presetName);
    shell::PluginState state = captureState();
    state.presetName = presetName;

    if (const juce::Result written = shell::writePresetFile (file, state); written.failed())
        return written;

    refreshUserPresetNames();
    const int userIndex = [&] { const juce::ScopedLock lock (messageStateLock); return userPresetNames.indexOf (presetName, true); }();

    if (userIndex < 0)
        return juce::Result::fail ("The preset was written to " + file.getFullPathName()
                                   + " but does not appear in the preset list. Check that the file is still there.");

    currentPresetIndex = getNumFactoryPresets() + userIndex;
    sendChangeMessage();
    return juce::Result::ok();
}

juce::Result RatchetProcessor::deleteUserPreset (int presetIndex)
{
    const int numFactory = getNumFactoryPresets();

    if (presetIndex < numFactory)
        return juce::Result::fail ("'" + getPresetName (presetIndex) + "' is a factory preset; factory presets are read-only.");

    const juce::String name = getPresetName (presetIndex);

    if (name.isEmpty())
        return juce::Result::fail ("There is no preset at index " + juce::String (presetIndex) + ".");

    if (const juce::Result deleted = shell::deletePresetFile (shell::userPresetFile (name)); deleted.failed())
        return deleted;

    refreshUserPresetNames();

    // The sound stays as it is; only the index into the shortened list changes. Deleting the
    // current preset leaves its settings loaded under its old name, no longer in the list.
    const int current = currentPresetIndex.load();

    if (current == presetIndex)
    {
        const juce::ScopedLock lock (messageStateLock);
        unlistedPresetName = name;
        currentPresetIndex = -1;
    }
    else if (current > presetIndex)
        currentPresetIndex = current - 1;

    sendChangeMessage();
    return juce::Result::ok();
}

//==============================================================================
// Private helpers

juce::AudioProcessorParameter* RatchetProcessor::getBypassParameter() const
{
    return parameterObjects[shell::slot (shell::ParamIndex::bypass)];
}

shell::ParameterValues RatchetProcessor::readParameterValues() const
{
    shell::ParameterValues values {};

    for (std::size_t i = 0; i < shell::numParameters; ++i)
        values[i] = rawParameterValues[i]->load (std::memory_order_relaxed);

    return values;
}

shell::PluginState RatchetProcessor::captureState() const
{
    return { .values = readParameterValues(), .pattern = getPattern(), .presetName = getCurrentPresetName() };
}

void RatchetProcessor::applyState (const shell::PluginState& state)
{
    // RangedAudioParameter::convertTo0to1 snaps a stored value into the parameter's range first,
    // so an out-of-range value in a damaged file (a negative frequency) cannot become NaN.
    for (std::size_t i = 0; i < shell::numParameters; ++i)
        parameterObjects[i]->setValueNotifyingHost (parameterObjects[i]->convertTo0to1 (state.values[i]));

    storePattern (state.pattern);
    presetJustLoaded = true;
    sendChangeMessage();
}

shell::StateReadResult RatchetProcessor::readPresetState (int presetIndex) const
{
    const int numFactory = getNumFactoryPresets();

    if (presetIndex >= 0 && presetIndex < numFactory)
        return factoryPresets[static_cast<std::size_t> (presetIndex)];

    const juce::String name = getPresetName (presetIndex);

    if (name.isEmpty())
        return shell::StateError { "There is no preset at index " + juce::String (presetIndex) };

    return shell::readPresetFile (shell::userPresetFile (name));
}

juce::String RatchetProcessor::getPresetName (int presetIndex) const
{
    return getPresetNames()[presetIndex];
}

void RatchetProcessor::refreshUserPresetNames()
{
    const juce::StringArray names = shell::listUserPresetNames();
    const juce::ScopedLock lock (messageStateLock);
    userPresetNames = names;
}

void RatchetProcessor::storePattern (const ratchet::Pattern& newPattern)
{
    const juce::ScopedLock lock (messageStateLock);
    pattern = newPattern;

    const juce::SpinLock::ScopedLockType handOff (patternHandOffLock);
    pendingPattern = newPattern;
    patternPending = true;
}

void RatchetProcessor::takeNewestPattern()
{
    if (! patternPending.load())
        return;

    // If the message side is writing at this instant, the pattern is taken at the next block.
    const juce::SpinLock::ScopedTryLockType handOff (patternHandOffLock);

    if (handOff.isLocked())
    {
        audioPattern = pendingPattern;
        patternPending = false;
    }
}

void RatchetProcessor::pushDisplayFrames (std::span<const ratchet::DisplayFrame> frames)
{
    std::size_t next = 0;
    displayFifo.write (static_cast<int> (frames.size())).forEach ([&] (int slot) { displaySlots[static_cast<std::size_t> (slot)] = frames[next++]; });
}

//==============================================================================
// juce::AudioProcessor

void RatchetProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    preparedSampleRate = sampleRate;
    preparedBlockSize = samplesPerBlock;
    keySignalSeen = false;

    ratchet::prepare (engine, sampleRate, samplesPerBlock);

    const auto chunkCapacity = static_cast<std::size_t> (std::max (samplesPerBlock, 0));
    monoLeft.assign (chunkCapacity, 0.0f);
    monoRight.assign (chunkCapacity, 0.0f);
    displayScratch.assign (static_cast<std::size_t> (displayFramesPerChunk (sampleRate, samplesPerBlock)), ratchet::DisplayFrame {});

    // processBlock is not running here, so the audio-side pattern can be set directly.
    const juce::ScopedLock lock (messageStateLock);
    patternPending = false;
    audioPattern = pattern;
}

void RatchetProcessor::releaseResources() {}

bool RatchetProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto main = layouts.getMainInputChannelSet();

    if (main != layouts.getMainOutputChannelSet())
        return false;

    if (main != juce::AudioChannelSet::mono() && main != juce::AudioChannelSet::stereo())
        return false;

    const auto sidechain = layouts.getChannelSet (true, 1);
    return sidechain.isDisabled()
        || sidechain == juce::AudioChannelSet::mono()
        || sidechain == juce::AudioChannelSet::stereo();
}

void RatchetProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    if (preparedBlockSize <= 0)
    {
        jassertfalse;   // the host called processBlock before prepareToPlay; nothing is allocated
        midiMessages.clear();
        return;
    }

    takeNewestPattern();
    const ratchet::EngineParams params = shell::toEngineParams (readParameterValues());
    const bool justLoaded = presetJustLoaded.exchange (false);

    const juce::AudioPlayHead* hostPlayHead = getPlayHead();
    lastHostTime = mergeHostTime (hostPlayHead != nullptr ? hostPlayHead->getPosition() : juce::nullopt, lastHostTime);

    auto mainBus = getBusBuffer (buffer, true, 0);
    const bool mono = mainBus.getNumChannels() == 1;

    // With no key the engine keys from the main input. A host may enable the sidechain bus with
    // nothing routed to it and feed silence, so the key counts as connected only once it has
    // carried signal: sidechain presets then still sound when auditioned.
    const auto* sidechainBus = getBus (true, 1);
    const bool keyBusEnabled = sidechainBus != nullptr && sidechainBus->isEnabled() && sidechainBus->getNumberOfChannels() > 0;
    const auto keyBus = keyBusEnabled ? getBusBuffer (buffer, true, 1) : juce::AudioBuffer<float>();
    keySignalSeen = keySignalSeen || (keyBusEnabled && keyBus.getMagnitude (0, buffer.getNumSamples()) > 0.0f);
    const bool hasKey = keyBusEnabled && keySignalSeen;

    const int numSamples = buffer.getNumSamples();

    for (int start = 0; start < numSamples; start += preparedBlockSize)
    {
        const int length = std::min (preparedBlockSize, numSamples - start);
        const bool lastChunk = start + length == numSamples;
        const auto chunkLength = static_cast<std::size_t> (length);

        float* const mainLeft = mainBus.getWritePointer (0, start);
        float* const left = mono ? monoLeft.data() : mainLeft;
        float* const right = mono ? monoRight.data() : mainBus.getWritePointer (1, start);

        if (mono)
        {
            std::copy_n (mainLeft, length, monoLeft.data());
            std::copy_n (mainLeft, length, monoRight.data());
        }

        const ratchet::AudioBlock audio {
            .left = { left, chunkLength },
            .right = { right, chunkLength },
            .keyLeft = hasKey ? std::span<const float> (keyBus.getReadPointer (0, start), chunkLength) : std::span<const float>(),
            .keyRight = hasKey ? std::span<const float> (keyBus.getReadPointer (keyBus.getNumChannels() - 1, start), chunkLength)
                               : std::span<const float>()
        };

        const int numEvents = collectMidiEvents (midiMessages, start,
                                                 lastChunk ? std::numeric_limits<int>::max() : start + length,
                                                 length, midiEvents);
        const ratchet::HostTime time = advanceHostTime (lastHostTime, start, preparedSampleRate);

        const ratchet::ProcessContext context { .params = params,
                                                .pattern = audioPattern,
                                                .host = time,
                                                .midi = { midiEvents.data(), static_cast<std::size_t> (numEvents) },
                                                .presetBank = presetBank,
                                                .presetJustLoaded = justLoaded && start == 0 };

        const int numFrames = ratchet::process (engine, context, audio, displayScratch);
        pushDisplayFrames ({ displayScratch.data(), static_cast<std::size_t> (std::clamp (numFrames, 0, static_cast<int> (displayScratch.size()))) });

        if (mono)
            for (int i = 0; i < length; ++i)
                mainLeft[i] = 0.5f * (monoLeft[static_cast<std::size_t> (i)] + monoRight[static_cast<std::size_t> (i)]);
    }

    midiMessages.clear();   // an effect passes no MIDI on
}

juce::AudioProcessorEditor* RatchetProcessor::createEditor() { return createRatchetEditor (*this); }
bool RatchetProcessor::hasEditor() const { return true; }

const juce::String RatchetProcessor::getName() const { return JucePlugin_Name; }
bool RatchetProcessor::acceptsMidi() const { return true; }
bool RatchetProcessor::producesMidi() const { return false; }
bool RatchetProcessor::isMidiEffect() const { return false; }
double RatchetProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
// Host program list: the same list as getPresetNames()

int RatchetProcessor::getNumPrograms() { return getPresetNames().size(); }
int RatchetProcessor::getCurrentProgram() { return std::max (0, getCurrentPresetIndex()); }   // hosts need a valid index
void RatchetProcessor::setCurrentProgram (int index) { loadPreset (index); }
const juce::String RatchetProcessor::getProgramName (int index) { return getPresetName (index); }

void RatchetProcessor::changeProgramName (int index, const juce::String& newName)
{
    // Presets are renamed by saving under a new name in the editor; hosts cannot rename them.
    juce::Logger::writeToLog ("Ratchet: event=changeProgramName outcome=ignored index=" + juce::String (index)
                              + " newName=\"" + newName + "\" reason=\"presets are renamed from the editor\"");
}

//==============================================================================
// State

void RatchetProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const std::unique_ptr<juce::XmlElement> xml = shell::stateToTree (captureState()).createXml();
    jassert (xml != nullptr);
    copyXmlToBinary (*xml, destData);
}

void RatchetProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const juce::String source = "host data of " + juce::String (sizeInBytes) + " bytes";
    const std::unique_ptr<juce::XmlElement> xml = getXmlFromBinary (data, sizeInBytes);

    if (xml == nullptr)
    {
        logRejectedState ("setStateInformation", "the data holds no Ratchet XML state", source);
        return;
    }

    const shell::StateReadResult stored = shell::treeToState (juce::ValueTree::fromXml (*xml));

    if (const auto* error = std::get_if<shell::StateError> (&stored))
    {
        logRejectedState ("setStateInformation", error->reason, source);
        return;
    }

    const auto& state = std::get<shell::PluginState> (stored);

    // A preset that is no longer in the list (its file was deleted or renamed) keeps its name
    // with index -1, so the project saves back exactly the name it loaded.
    const int presetIndex = getPresetNames().indexOf (state.presetName);
    {
        const juce::ScopedLock lock (messageStateLock);
        unlistedPresetName = presetIndex < 0 ? state.presetName : juce::String();
    }
    currentPresetIndex = presetIndex;

    applyState (state);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RatchetProcessor();
}
