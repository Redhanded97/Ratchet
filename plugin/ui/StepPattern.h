#pragma once

// The step pattern row (32 cells, length control) and the detail strip that edits the
// selected step. Pattern edits are pure functions returning a new ratchet::Pattern.

#include <functional>
#include <optional>

#include <juce_audio_utils/juce_audio_utils.h>

#include "dsp/Types.h"

namespace ui
{

/** pattern with step index switched on or off. */
ratchet::Pattern withStepToggled (const ratchet::Pattern& pattern, int index);

/** pattern with step index replaced by step. */
ratchet::Pattern withStep (const ratchet::Pattern& pattern, int index, const ratchet::Step& step);

/** pattern with a new length, limited to 1..maxPatternSteps. */
ratchet::Pattern withLength (const ratchet::Pattern& pattern, int length);

/** True when the step sets anything of its own instead of following the main controls. */
bool stepHasOverrides (const ratchet::Step& step);

/** Combo item ID of a step's repeats: 1 is "Panel", n + 1 is n repeats. */
int repeatsItemId (std::optional<int> repeats);
std::optional<int> repeatsFromItemId (int itemId);

/** Combo item ID of a step's slice: 1 is "Panel", d + 2 is division index d. */
int sliceItemId (std::optional<int> sliceDivision);
std::optional<int> sliceFromItemId (int itemId);

/** Combo item ID of a step's pitch: semitones -12..+12 map to 1..25. */
int pitchItemId (int semitones);
int pitchFromItemId (int itemId);

/** The 32 step cells. A left-click calls onStepClicked with the step index (toggle and
    select); a right-click calls onStepSelected (select only). */
class StepRow final : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    StepRow();

    std::function<void (int)> onStepClicked;
    std::function<void (int)> onStepSelected;

    void setPattern (const ratchet::Pattern& newPattern);
    void setSelectedStep (int index);
    void setPlayheadStep (int index);

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& event) override;

private:
    juce::Rectangle<int> cellBounds (int index) const;
    juce::Rectangle<int> cellArea() const;

    ratchet::Pattern pattern;
    int selectedStep;
    int playheadStep;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StepRow)
};

/** One line of controls editing the selected step. Every edit calls onStepEdited with the new step. */
class StepDetail final : public juce::Component
{
public:
    /** divisionNames: the slice division names, in division-index order. */
    explicit StepDetail (const juce::StringArray& divisionNames);

    std::function<void (const ratchet::Step&)> onStepEdited;

    void setStep (int index, const ratchet::Step& step);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void sendEdit();

    ratchet::Step shownStep;
    juce::Label titleLabel, repeatsLabel, sliceLabel, pitchLabel, chanceLabel;
    juce::ComboBox repeatsCombo, sliceCombo, pitchCombo;
    juce::Slider chanceSlider;
    juce::TextButton reverseButton;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StepDetail)
};

} // namespace ui
