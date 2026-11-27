#include "ControlCells.h"

#include <stdexcept>
#include <string>

#include "Theme.h"

namespace ui
{

namespace
{

using Apvts = juce::AudioProcessorValueTreeState;

constexpr int nameHeight = 20;
constexpr int widgetTop = 24;
constexpr int widgetHeight = 28;
constexpr int valueBoxHeight = 18;

juce::RangedAudioParameter& parameterFor (Apvts& state, const char* parameterId)
{
    juce::RangedAudioParameter* const parameter = state.getParameter (parameterId);

    if (parameter == nullptr)
        throw std::invalid_argument (std::string ("The editor refers to an unknown parameter ID '") + parameterId + "'");

    return *parameter;
}

/** The part of a cell that holds the name, the same in every cell so names line up. */
juce::Rectangle<int> nameArea (juce::Rectangle<int> cell) { return cell.removeFromBottom (nameHeight); }

/** Common parts of every cell: size, ID and the name underneath. */
class Cell : public juce::Component
{
public:
    explicit Cell (const ControlSpec& spec)
    {
        setComponentID (spec.parameterId);
        styleCaption (nameLabel, spec.label, juce::Justification::centred);
        nameLabel.setTooltip (spec.tooltip);
        addAndMakeVisible (nameLabel);
    }

    void resized() override { nameLabel.setBounds (nameArea (getLocalBounds())); }

private:
    juce::Label nameLabel;
};

class KnobCell final : public Cell
{
public:
    KnobCell (Apvts& state, const ControlSpec& spec)
        : Cell (spec)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, true, spec.width, valueBoxHeight);
        slider.setTooltip (spec.tooltip);
        addAndMakeVisible (slider);
        attachment = std::make_unique<Apvts::SliderAttachment> (state, spec.parameterId, slider);
    }

    void resized() override
    {
        Cell::resized();
        slider.setBounds (getLocalBounds().withTrimmedBottom (nameHeight + 1));
    }

private:
    juce::Slider slider;
    std::unique_ptr<Apvts::SliderAttachment> attachment;
};

class ChoiceCell final : public Cell
{
public:
    ChoiceCell (Apvts& state, const ControlSpec& spec, const juce::StringArray& choices)
        : Cell (spec)
    {
        combo.addItemList (choices, 1);
        combo.setTooltip (spec.tooltip);
        addAndMakeVisible (combo);
        attachment = std::make_unique<Apvts::ComboBoxAttachment> (state, spec.parameterId, combo);
    }

    void resized() override
    {
        Cell::resized();
        combo.setBounds (getLocalBounds().reduced (6, 0).withY (widgetTop).withHeight (widgetHeight));
    }

private:
    juce::ComboBox combo;
    std::unique_ptr<Apvts::ComboBoxAttachment> attachment;
};

class ToggleCell final : public Cell
{
public:
    ToggleCell (Apvts& state, const ControlSpec& spec)
        : Cell (spec)
    {
        button.setClickingTogglesState (true);
        button.setTooltip (spec.tooltip);
        button.onStateChange = [this] { showState(); };
        addAndMakeVisible (button);
        attachment = std::make_unique<Apvts::ButtonAttachment> (state, spec.parameterId, button);
        showState();
    }

    void resized() override
    {
        Cell::resized();
        button.setBounds (getLocalBounds().reduced (12, 0).withY (widgetTop).withHeight (widgetHeight));
    }

private:
    void showState() { button.setButtonText (button.getToggleState() ? "On" : "Off"); }

    juce::TextButton button;
    std::unique_ptr<Apvts::ButtonAttachment> attachment;
};

std::unique_ptr<juce::Component> createUnsizedCell (Apvts& state, const ControlSpec& spec)
{
    juce::RangedAudioParameter& parameter = parameterFor (state, spec.parameterId);

    if (const auto* choice = dynamic_cast<juce::AudioParameterChoice*> (&parameter))
        return std::make_unique<ChoiceCell> (state, spec, choice->choices);

    if (dynamic_cast<juce::AudioParameterBool*> (&parameter) != nullptr)
        return std::make_unique<ToggleCell> (state, spec);

    return std::make_unique<KnobCell> (state, spec);
}

} // namespace

std::unique_ptr<juce::Component> createControlCell (Apvts& state, const ControlSpec& spec)
{
    // The size is set after construction so that the cell's own resized() lays it out.
    std::unique_ptr<juce::Component> cell = createUnsizedCell (state, spec);
    cell->setSize (spec.width, cellHeight);
    return cell;
}

juce::Component* findComponentWithId (juce::Component& root, const juce::String& id)
{
    if (root.getComponentID() == id)
        return &root;

    for (juce::Component* const child : root.getChildren())
        if (juce::Component* const found = findComponentWithId (*child, id))
            return found;

    return nullptr;
}

void styleCaption (juce::Label& label, const juce::String& text, juce::Justification justification)
{
    label.setText (text, juce::dontSendNotification);
    label.setFont (theme::plainFont (theme::captionHeight));
    label.setColour (juce::Label::textColourId, theme::mutedText);
    label.setJustificationType (justification);
    label.setInterceptsMouseClicks (false, false);
}

//==============================================================================
CellRow::CellRow (Apvts& state, const juce::String& caption, const std::vector<ControlSpec>& specs)
{
    styleCaption (captionLabel, caption, juce::Justification::centredLeft);
    captionLabel.setFont (theme::boldFont (theme::captionHeight));
    addAndMakeVisible (captionLabel);

    for (const ControlSpec& spec : specs)
    {
        cells.push_back (createControlCell (state, spec));
        cellWidths.push_back (spec.width);
        addAndMakeVisible (*cells.back());
    }
}

void CellRow::resized()
{
    juce::Rectangle<int> area = getLocalBounds();
    captionLabel.setBounds (area.removeFromLeft (rowCaptionWidth).withHeight (cellHeight - nameHeight));

    for (std::size_t i = 0; i < cells.size(); ++i)
    {
        if (! cells[i]->isVisible())
            continue;

        cells[i]->setBounds (area.removeFromLeft (cellWidths[i]).withHeight (cellHeight));
        area.removeFromLeft (cellGap);
    }
}

//==============================================================================
HeaderKnob::HeaderKnob (Apvts& state, const ControlSpec& spec)
    : attachment (state, spec.parameterId, slider)
{
    setComponentID (spec.parameterId);
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxRight, true, 52, valueBoxHeight);
    slider.setTooltip (spec.tooltip);
    addAndMakeVisible (slider);

    styleCaption (nameLabel, spec.label, juce::Justification::centredRight);
    nameLabel.setTooltip (spec.tooltip);
    addAndMakeVisible (nameLabel);
}

void HeaderKnob::resized()
{
    juce::Rectangle<int> area = getLocalBounds();
    nameLabel.setBounds (area.removeFromLeft (34));
    slider.setBounds (area);
}

//==============================================================================
HeaderToggle::HeaderToggle (Apvts& state, const ControlSpec& spec)
    : attachment (state, spec.parameterId, button)
{
    setComponentID (spec.parameterId);
    button.setButtonText (spec.label);
    button.setClickingTogglesState (true);
    button.setTooltip (spec.tooltip);
    addAndMakeVisible (button);
}

void HeaderToggle::resized() { button.setBounds (getLocalBounds()); }

} // namespace ui
