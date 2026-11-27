#include "PresetBar.h"

#include <initializer_list>

#include "ParamIds.h"
#include "PluginProcessor.h"
#include "Theme.h"

namespace ui
{

namespace
{

constexpr int confirmResult = 1;
constexpr int cancelResult = 0;
const juce::String nameEditorId = "name";

} // namespace

PresetBar::PresetBar (RatchetProcessor& processorToUse)
    : processor (processorToUse),
      bypassToggle (processorToUse.getValueTreeState(),
                    { paramid::bypass, "Bypass", "Passes the dry signal through untouched. The input keeps being recorded.", 0 }),
      mixKnob (processorToUse.getValueTreeState(),
               { paramid::mix, "Mix", "Level of the ratchet output while an event plays. Double-click for 100%.", 0 }),
      shownFactoryCount (-1)
{
    titleLabel.setText ("Ratchet", juce::dontSendNotification);
    titleLabel.setFont (theme::boldFont (theme::titleHeight));
    titleLabel.setColour (juce::Label::textColourId, theme::text);

    previousButton.setButtonText ("<");
    previousButton.setTooltip ("Load the previous preset.");
    previousButton.onClick = [this] { loadNeighbour (-1); };

    nextButton.setButtonText (">");
    nextButton.setTooltip ("Load the next preset.");
    nextButton.onClick = [this] { loadNeighbour (1); };

    presetCombo.setTooltip ("Choose a preset. Factory presets come first, then your own.");
    presetCombo.onChange = [this] { loadSelectedPreset(); };

    saveButton.setButtonText ("Save");
    saveButton.setTooltip ("Save the current settings into this user preset. On a factory preset this asks for a new name.");
    saveButton.onClick = [this] { save(); };

    saveAsButton.setButtonText ("Save As");
    saveAsButton.setTooltip ("Save the current settings as a new user preset.");
    saveAsButton.onClick = [this] { openSaveAsDialog(); };

    deleteButton.setButtonText ("Delete");
    deleteButton.setTooltip ("Delete this user preset. Factory presets cannot be deleted.");
    deleteButton.onClick = [this] { confirmDelete(); };

    for (juce::Component* const child : std::initializer_list<juce::Component*> {
             &titleLabel, &previousButton, &presetCombo, &nextButton, &saveButton, &saveAsButton, &deleteButton,
             &bypassToggle, &mixKnob })
        addAndMakeVisible (child);

    refresh();
}

PresetBar::~PresetBar()
{
    if (saveAsWindow != nullptr)
        saveAsWindow->exitModalState (cancelResult);
}

void PresetBar::refresh()
{
    const juce::StringArray names = processor.getPresetNames();
    const int numFactory = processor.getNumFactoryPresets();

    if (names != shownNames || numFactory != shownFactoryCount)
    {
        shownNames = names;
        shownFactoryCount = numFactory;
        presetCombo.clear (juce::dontSendNotification);
        presetCombo.addSectionHeading ("Factory");

        for (int index = 0; index < names.size(); ++index)
        {
            if (index == numFactory)
            {
                presetCombo.addSeparator();
                presetCombo.addSectionHeading ("User");
            }

            presetCombo.addItem (names[index], index + 1);
        }
    }

    // Index -1: the loaded settings belong to a preset that is no longer in the list. The box
    // then shows that preset's name with a note instead of a list entry.
    const int current = processor.getCurrentPresetIndex();
    const juce::String currentName = processor.getCurrentPresetName();
    presetCombo.setTextWhenNothingSelected (currentName.isEmpty() ? juce::String ("Unsaved settings") : currentName + " (file missing)");
    presetCombo.setSelectedId (current + 1, juce::dontSendNotification);
    deleteButton.setEnabled (current >= numFactory);
    previousButton.setEnabled (names.size() > 1);
    nextButton.setEnabled (names.size() > 1);
}

void PresetBar::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRect (getLocalBounds());
    g.setColour (theme::outline);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, static_cast<float> (getWidth()));
}

void PresetBar::resized()
{
    juce::Rectangle<int> area = getLocalBounds().reduced (16, 0);
    const int buttonHeight = 30;
    const auto place = [&area, buttonHeight] (juce::Component& component, int width, int gapAfter)
    {
        component.setBounds (area.removeFromLeft (width).withSizeKeepingCentre (width, buttonHeight));
        area.removeFromLeft (gapAfter);
    };

    place (titleLabel, 104, 8);
    place (previousButton, 30, 4);
    place (presetCombo, 240, 4);
    place (nextButton, 30, 20);
    place (saveButton, 64, 6);
    place (saveAsButton, 78, 6);
    place (deleteButton, 70, 0);

    mixKnob.setBounds (area.removeFromRight (136).withSizeKeepingCentre (136, 46));
    area.removeFromRight (16);
    bypassToggle.setBounds (area.removeFromRight (80).withSizeKeepingCentre (80, buttonHeight));
}

void PresetBar::loadSelectedPreset()
{
    const int index = presetCombo.getSelectedId() - 1;

    if (index >= 0 && index != processor.getCurrentPresetIndex())
        processor.loadPreset (index);
}

void PresetBar::loadNeighbour (int offset)
{
    const int count = processor.getPresetNames().size();

    if (count == 0)
        return;

    // From "not in the list" (-1), Next goes to the first preset and Previous to the last.
    const int current = processor.getCurrentPresetIndex();
    const int from = current < 0 && offset < 0 ? 0 : current;
    processor.loadPreset ((from + offset + count) % count);
}

void PresetBar::save()
{
    const int current = processor.getCurrentPresetIndex();

    if (current < processor.getNumFactoryPresets())
    {
        openSaveAsDialog();
        return;
    }

    reportFailure ("Could not save the preset", processor.saveUserPreset (processor.getPresetNames()[current]));
}

void PresetBar::openSaveAsDialog()
{
    const int current = processor.getCurrentPresetIndex();
    // A user preset, or one whose file has gone missing, suggests its own name.
    const bool factory = current >= 0 && current < processor.getNumFactoryPresets();
    const juce::String suggestion = factory ? juce::String() : processor.getCurrentPresetName();

    saveAsWindow = std::make_unique<juce::AlertWindow> ("Save preset as", "Name of the user preset:",
                                                        juce::MessageBoxIconType::NoIcon, this);
    saveAsWindow->setLookAndFeel (&getLookAndFeel());
    saveAsWindow->addTextEditor (nameEditorId, suggestion);
    saveAsWindow->addButton ("Save", confirmResult, juce::KeyPress (juce::KeyPress::returnKey));
    saveAsWindow->addButton ("Cancel", cancelResult, juce::KeyPress (juce::KeyPress::escapeKey));

    saveAsWindow->enterModalState (true,
                                   juce::ModalCallbackFunction::create ([safeThis = juce::Component::SafePointer<PresetBar> (this)] (int result)
                                                                        {
                                                                            if (safeThis != nullptr)
                                                                                safeThis->saveAsDialogFinished (result);
                                                                        }),
                                   false);

    if (juce::TextEditor* const editor = saveAsWindow->getTextEditor (nameEditorId))
        editor->grabKeyboardFocus();
}

void PresetBar::saveAsDialogFinished (int result)
{
    if (saveAsWindow == nullptr)
        return;

    const juce::String presetName = saveAsWindow->getTextEditorContents (nameEditorId).trim();
    saveAsWindow->setVisible (false);

    if (result != confirmResult)
        return;

    const int existing = processor.getPresetNames().indexOf (presetName);

    if (existing >= processor.getNumFactoryPresets())
    {
        askToConfirm ("Replace preset?", "A user preset called '" + presetName + "' already exists. Replace it with the current settings?",
                      "Replace", [this, presetName] { saveAs (presetName); });
        return;
    }

    saveAs (presetName);
}

void PresetBar::saveAs (const juce::String& presetName)
{
    reportFailure ("Could not save the preset", processor.saveUserPreset (presetName));
}

void PresetBar::confirmDelete()
{
    const int current = processor.getCurrentPresetIndex();

    if (current < processor.getNumFactoryPresets())
        return;

    const juce::String presetName = processor.getPresetNames()[current];
    askToConfirm ("Delete preset?", "Delete the user preset '" + presetName + "'? Its file is removed and this cannot be undone.",
                  "Delete", [this] { deleteCurrent(); });
}

void PresetBar::deleteCurrent()
{
    reportFailure ("Could not delete the preset", processor.deleteUserPreset (processor.getCurrentPresetIndex()));
}

void PresetBar::askToConfirm (const juce::String& title, const juce::String& message, const juce::String& confirmText,
                              std::function<void()> onConfirm)
{
    const juce::MessageBoxOptions options = juce::MessageBoxOptions()
                                                .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                                .withTitle (title)
                                                .withMessage (message)
                                                .withButton (confirmText, confirmResult)
                                                .withButton ("Cancel", cancelResult)
                                                .withAssociatedComponent (this);

    messageBox = juce::AlertWindow::showScopedAsync (
        options, [safeThis = juce::Component::SafePointer<PresetBar> (this), onConfirm] (int result)
        {
            if (safeThis != nullptr && result == confirmResult)
                onConfirm();
        });
}

void PresetBar::reportFailure (const juce::String& title, const juce::Result& result)
{
    if (result.wasOk())
        return;

    const juce::MessageBoxOptions options = juce::MessageBoxOptions()
                                                .withIconType (juce::MessageBoxIconType::WarningIcon)
                                                .withTitle (title)
                                                .withMessage (result.getErrorMessage())
                                                .withButton ("OK", cancelResult)
                                                .withAssociatedComponent (this);

    messageBox = juce::AlertWindow::showScopedAsync (options, nullptr);
}

} // namespace ui
