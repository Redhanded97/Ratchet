#pragma once

// Parameter controls laid out on one grid. Every control is a fixed-height "cell" with
// its name underneath; the cell's component ID is the parameter ID, so each parameter
// can be found (and counted) in the component tree.

#include <memory>
#include <vector>

#include <juce_audio_utils/juce_audio_utils.h>

namespace ui
{

/** One parameter control: the parameter, its on-screen name, its tooltip and its cell width. */
struct ControlSpec
{
    const char* parameterId;
    const char* label;
    const char* tooltip;
    int width;
};

inline constexpr int knobCellWidth = 84;
inline constexpr int choiceCellWidth = 100;
inline constexpr int wideChoiceCellWidth = 140;
inline constexpr int cellHeight = 96;
inline constexpr int cellGap = 6;
inline constexpr int rowCaptionWidth = 104;

/** A knob, combo box or toggle for the parameter, chosen from its type (choice, bool or
    number) and bound with an AudioProcessorValueTreeState attachment. */
std::unique_ptr<juce::Component> createControlCell (juce::AudioProcessorValueTreeState& state, const ControlSpec& spec);

/** The first component under root (root included) whose component ID is id, or nullptr. */
juce::Component* findComponentWithId (juce::Component& root, const juce::String& id);

/** A small muted text label, used for names and captions. */
void styleCaption (juce::Label& label, const juce::String& text, juce::Justification justification);

/** A captioned row of control cells, laid out left to right. Hidden cells take no space. */
class CellRow final : public juce::Component
{
public:
    CellRow (juce::AudioProcessorValueTreeState& state, const juce::String& caption, const std::vector<ControlSpec>& specs);

    void resized() override;

private:
    juce::Label captionLabel;
    std::vector<std::unique_ptr<juce::Component>> cells;
    std::vector<int> cellWidths;   // from the specs; a cell's current width may be stale while hidden

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CellRow)
};

/** The compact Mix knob of the header bar: knob on the left, name and value on the right. */
class HeaderKnob final : public juce::Component
{
public:
    HeaderKnob (juce::AudioProcessorValueTreeState& state, const ControlSpec& spec);

    void resized() override;

private:
    juce::Slider slider;
    juce::Label nameLabel;
    juce::AudioProcessorValueTreeState::SliderAttachment attachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HeaderKnob)
};

/** A lit toggle button bound to a bool parameter, labelled with the parameter's own name. */
class HeaderToggle final : public juce::Component
{
public:
    HeaderToggle (juce::AudioProcessorValueTreeState& state, const ControlSpec& spec);

    void resized() override;

private:
    juce::TextButton button;
    juce::AudioProcessorValueTreeState::ButtonAttachment attachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HeaderToggle)
};

} // namespace ui
