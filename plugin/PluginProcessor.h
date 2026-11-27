#pragma once

#include <array>
#include <atomic>
#include <span>
#include <vector>

#include <juce_audio_utils/juce_audio_utils.h>

#include "dsp/Engine.h"
#include "Parameters.h"
#include "PluginState.h"

/** The VST3 processor: adapts the host (buses, transport, MIDI, state) to ratchet::Engine.
    It is a ChangeBroadcaster: it sends a change message on the message thread whenever
    the pattern, the preset list or the current preset changes. */
class RatchetProcessor final : public juce::AudioProcessor,
                               public juce::ChangeBroadcaster
{
public:
    RatchetProcessor();
    ~RatchetProcessor() override;

    //==========================================================================
    // Editor API. Frozen contract with the editor; message thread only.

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept;

    /** The step pattern as the editor should show it. */
    ratchet::Pattern getPattern() const;

    /** Replaces the step pattern and hands it to the audio thread. */
    void setPattern (const ratchet::Pattern& pattern);

    /** Moves pending display frames into destination and returns how many were written. */
    int popDisplayFrames (std::span<ratchet::DisplayFrame> destination);

    /** Factory presets first, then user presets. */
    juce::StringArray getPresetNames() const;
    int getNumFactoryPresets() const;

    /** Index into getPresetNames(), or -1 when the loaded settings came from a preset that is
        no longer in the list (its file was deleted or renamed). */
    int getCurrentPresetIndex() const;

    /** The current preset's name; for index -1, the name stored with the loaded settings. */
    juce::String getCurrentPresetName() const;

    void loadPreset (int presetIndex);

    /** Writes the current state as a user preset, replacing one of the same name. */
    juce::Result saveUserPreset (const juce::String& presetName);

    /** Deletes a user preset. Fails for factory presets. */
    juce::Result deleteUserPreset (int presetIndex);

    //==========================================================================
    // juce::AudioProcessor

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

private:
    static constexpr int displayFifoSize = 512;          // about 5 s of frames at 100 Hz
    static constexpr int maxMidiEventsPerChunk = 256;    // extra events in one chunk are dropped

    /** The host's own bypass, crossfaded by the engine through EngineParams::bypass. */
    juce::AudioProcessorParameter* getBypassParameter() const override;

    /** Every parameter, one atomic load each. Real-time safe. */
    shell::ParameterValues readParameterValues() const;

    /** Parameters, pattern and current preset name, for saving. */
    shell::PluginState captureState() const;

    /** The one loader for project state, factory presets and user presets: sets every
        parameter, hands the pattern to the audio thread, flags presetJustLoaded and sends
        a change message. Safe from any thread except the audio thread. */
    void applyState (const shell::PluginState& state);

    /** The stored state of preset presetIndex (factory or user). */
    shell::StateReadResult readPresetState (int presetIndex) const;

    juce::String getPresetName (int presetIndex) const;
    void refreshUserPresetNames();

    /** Stores the pattern for the editor and leaves a copy for the audio thread; the newest
        copy wins however many changes were made since the audio thread last ran. Any thread
        except the audio thread. */
    void storePattern (const ratchet::Pattern& newPattern);

    /** Audio thread: adopts the pending pattern, if any. Never waits. */
    void takeNewestPattern();

    /** Audio thread: queues frames for popDisplayFrames(); frames that do not fit are dropped,
        which only happens while no editor is draining the queue. */
    void pushDisplayFrames (std::span<const ratchet::DisplayFrame> frames);

    // ---- Parameters and presets (constant after construction) ----
    juce::AudioProcessorValueTreeState parameters;
    const std::array<juce::RangedAudioParameter*, shell::numParameters> parameterObjects;
    const std::array<std::atomic<float>*, shell::numParameters> rawParameterValues;
    const std::vector<shell::PluginState> factoryPresets;
    const std::array<ratchet::EngineParams, ratchet::numPresetSlots> presetBank;

    // ---- Message-side state, guarded by messageStateLock (never taken on the audio thread) ----
    juce::CriticalSection messageStateLock;
    ratchet::Pattern pattern;
    juce::StringArray userPresetNames;
    juce::String unlistedPresetName;                     // the loaded preset's name while currentPresetIndex is -1
    std::atomic<int> currentPresetIndex { 0 };

    // ---- Hand-offs between the message side and the audio thread (the audio thread never waits) ----
    juce::SpinLock patternHandOffLock;                   // guards pendingPattern; the audio thread only tries it
    ratchet::Pattern pendingPattern {};
    std::atomic<bool> patternPending { false };
    juce::AbstractFifo displayFifo { displayFifoSize };
    std::array<ratchet::DisplayFrame, displayFifoSize> displaySlots {};
    std::atomic<bool> presetJustLoaded { false };

    // ---- Audio-thread state, sized in prepareToPlay ----
    ratchet::Engine engine;
    ratchet::Pattern audioPattern;
    ratchet::HostTime lastHostTime;
    double preparedSampleRate = 0.0;
    int preparedBlockSize = 0;
    bool keySignalSeen = false;                          // the sidechain bus has carried signal since prepareToPlay
    std::vector<float> monoLeft, monoRight;
    std::vector<ratchet::DisplayFrame> displayScratch;
    std::array<ratchet::MidiEvent, maxMidiEventsPerChunk> midiEvents {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RatchetProcessor)
};
