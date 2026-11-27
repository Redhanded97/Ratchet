#pragma once

// The header bar: plug-in name, preset selector with previous / next, Save, Save As,
// Delete, and at the right the Bypass toggle and the Mix knob.

#include <functional>
#include <memory>

#include <juce_audio_utils/juce_audio_utils.h>

#include "ControlCells.h"

class RatchetProcessor;

namespace ui
{

class PresetBar final : public juce::Component
{
public:
    explicit PresetBar (RatchetProcessor& processorToUse);
    ~PresetBar() override;

    /** Re-reads the preset list and the current preset from the processor. */
    void refresh();

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void loadSelectedPreset();
    void loadNeighbour (int offset);
    void save();
    void openSaveAsDialog();
    void saveAsDialogFinished (int result);
    void saveAs (const juce::String& presetName);
    void confirmDelete();
    void deleteCurrent();

    /** Shows a confirmation box; onConfirm runs only when the user confirms. */
    void askToConfirm (const juce::String& title, const juce::String& message, const juce::String& confirmText,
                       std::function<void()> onConfirm);

    /** Shows result's error message when it failed. */
    void reportFailure (const juce::String& title, const juce::Result& result);

    RatchetProcessor& processor;
    juce::Label titleLabel;
    juce::TextButton previousButton, nextButton, saveButton, saveAsButton, deleteButton;
    juce::ComboBox presetCombo;
    HeaderToggle bypassToggle;
    HeaderKnob mixKnob;

    juce::StringArray shownNames;
    int shownFactoryCount;

    std::unique_ptr<juce::AlertWindow> saveAsWindow;
    juce::ScopedMessageBox messageBox;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBar)
};

} // namespace ui
