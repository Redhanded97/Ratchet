#include "StepPattern.h"

#include <cmath>
#include <initializer_list>

#include "ControlCells.h"
#include "Theme.h"

namespace ui
{

ratchet::Pattern withStepToggled (const ratchet::Pattern& pattern, int index)
{
    ratchet::Pattern result = pattern;
    ratchet::Step& step = result.steps[static_cast<std::size_t> (index)];
    step.on = ! step.on;
    return result;
}

ratchet::Pattern withStep (const ratchet::Pattern& pattern, int index, const ratchet::Step& step)
{
    ratchet::Pattern result = pattern;
    result.steps[static_cast<std::size_t> (index)] = step;
    return result;
}

ratchet::Pattern withLength (const ratchet::Pattern& pattern, int length)
{
    ratchet::Pattern result = pattern;
    result.length = juce::jlimit (1, ratchet::maxPatternSteps, length);
    return result;
}

bool stepHasOverrides (const ratchet::Step& step)
{
    return step.repeats.has_value() || step.sliceDivision.has_value() || step.pitchSemitones != 0 || step.reverse
        || step.chance < 1.0f;
}

int repeatsItemId (std::optional<int> repeats) { return repeats.has_value() ? *repeats + 1 : 1; }

std::optional<int> repeatsFromItemId (int itemId) { return itemId <= 1 ? std::nullopt : std::optional<int> (itemId - 1); }

int sliceItemId (std::optional<int> sliceDivision) { return sliceDivision.has_value() ? *sliceDivision + 2 : 1; }

std::optional<int> sliceFromItemId (int itemId) { return itemId <= 1 ? std::nullopt : std::optional<int> (itemId - 2); }

namespace
{

constexpr int pitchRange = 12;

} // namespace

int pitchItemId (int semitones) { return semitones + pitchRange + 1; }

int pitchFromItemId (int itemId) { return itemId - pitchRange - 1; }

namespace
{

constexpr int stepsPerBeat = 4;
constexpr int numberRowHeight = 16;
constexpr int playheadHeight = 4;
constexpr int stepGap = 2;
constexpr int beatGap = 6;
constexpr float dimmedAlpha = 0.3f;
constexpr int maxRepeats = 64;

} // namespace

//==============================================================================
StepRow::StepRow()
    : pattern {}, selectedStep (0), playheadStep (-1)
{
    setTooltip ("Click a step to switch it on or off and edit it in the line below; right-click only selects it. "
                "A dot marks a step with settings of its own. Dimmed steps are beyond the pattern length.");
}

void StepRow::setPattern (const ratchet::Pattern& newPattern)
{
    pattern = newPattern;
    repaint();
}

void StepRow::setSelectedStep (int index)
{
    selectedStep = index;
    repaint();
}

void StepRow::setPlayheadStep (int index)
{
    if (index == playheadStep)
        return;

    playheadStep = index;
    repaint();
}

juce::Rectangle<int> StepRow::cellArea() const { return getLocalBounds().withTrimmedTop (numberRowHeight).withTrimmedBottom (playheadHeight + 2); }

juce::Rectangle<int> StepRow::cellBounds (int index) const
{
    const juce::Rectangle<int> area = cellArea();
    const int numBeatGaps = ratchet::maxPatternSteps / stepsPerBeat - 1;
    const int numStepGaps = ratchet::maxPatternSteps - 1 - numBeatGaps;
    const float cellWidth = static_cast<float> (area.getWidth() - numStepGaps * stepGap - numBeatGaps * beatGap)
                          / static_cast<float> (ratchet::maxPatternSteps);
    const int beatsBefore = index / stepsPerBeat;
    const float x = static_cast<float> (area.getX()) + static_cast<float> (index) * cellWidth
                  + static_cast<float> ((index - beatsBefore) * stepGap + beatsBefore * beatGap);
    const int left = juce::roundToInt (x);
    return { left, area.getY(), juce::roundToInt (x + cellWidth) - left, area.getHeight() };
}

void StepRow::paint (juce::Graphics& g)
{
    g.setFont (theme::plainFont (theme::captionHeight));

    for (int index = 0; index < ratchet::maxPatternSteps; ++index)
    {
        const ratchet::Step& step = pattern.steps[static_cast<std::size_t> (index)];
        const juce::Rectangle<int> cell = cellBounds (index);
        const float alpha = index < pattern.length ? 1.0f : dimmedAlpha;

        if (index % stepsPerBeat == 0)
        {
            g.setColour (theme::mutedText.withMultipliedAlpha (alpha));
            g.drawText (juce::String (index + 1), cell.withY (0).withHeight (numberRowHeight).withWidth (40),
                        juce::Justification::centredLeft, false);
        }

        g.setColour ((step.on ? theme::accent : theme::widget).withMultipliedAlpha (alpha));
        g.fillRoundedRectangle (cell.toFloat(), 3.0f);

        if (stepHasOverrides (step))
        {
            g.setColour ((step.on ? theme::onAccent : theme::text).withMultipliedAlpha (alpha));
            g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre (cell.toFloat().getCentre()));
        }

        if (index == selectedStep)
        {
            g.setColour (theme::text);
            g.drawRoundedRectangle (cell.toFloat().reduced (1.0f), 3.0f, 2.0f);
        }

        if (index == playheadStep)
        {
            g.setColour (theme::text);
            g.fillRect (cell.withY (cell.getBottom() + 2).withHeight (playheadHeight));
        }
    }
}

void StepRow::mouseDown (const juce::MouseEvent& event)
{
    const std::function<void (int)>& handler = event.mods.isPopupMenu() ? onStepSelected : onStepClicked;

    for (int index = 0; index < ratchet::maxPatternSteps; ++index)
    {
        if (cellBounds (index).expanded (stepGap / 2 + 1, 0).contains (event.getPosition()) && handler != nullptr)
        {
            handler (index);
            return;
        }
    }
}

//==============================================================================
StepDetail::StepDetail (const juce::StringArray& divisionNames)
    : shownStep { false, std::nullopt, std::nullopt, 0, false, 1.0f }
{
    styleCaption (titleLabel, "Step 1", juce::Justification::centredLeft);
    titleLabel.setFont (theme::boldFont (theme::bodyHeight));
    titleLabel.setColour (juce::Label::textColourId, theme::text);
    styleCaption (repeatsLabel, "Repeats", juce::Justification::centredRight);
    styleCaption (sliceLabel, "Slice", juce::Justification::centredRight);
    styleCaption (pitchLabel, "Pitch", juce::Justification::centredRight);
    styleCaption (chanceLabel, "Chance", juce::Justification::centredRight);

    repeatsCombo.addItem ("Panel", 1);

    for (int repeats = 1; repeats <= maxRepeats; ++repeats)
        repeatsCombo.addItem (juce::String (repeats), repeatsItemId (repeats));

    repeatsCombo.setTooltip ("Hits for this step. Panel follows the main Repeats knob.");

    sliceCombo.addItem ("Panel", 1);

    for (int division = 0; division < divisionNames.size(); ++division)
        sliceCombo.addItem (divisionNames[division], sliceItemId (division));

    sliceCombo.setTooltip ("Slice length for this step. Panel follows the main Slice control.");

    for (int semitones = pitchRange; semitones >= -pitchRange; --semitones)
        pitchCombo.addItem ((semitones > 0 ? "+" : "") + juce::String (semitones) + " st", pitchItemId (semitones));

    pitchCombo.setTooltip ("Transposes every hit of this step, in semitones.");

    chanceSlider.setSliderStyle (juce::Slider::LinearBar);
    chanceSlider.setRange (0.0, 100.0, 1.0);
    chanceSlider.setDoubleClickReturnValue (true, 100.0);
    chanceSlider.setTextBoxIsEditable (false);
    chanceSlider.textFromValueFunction = [] (double value) { return juce::String (juce::roundToInt (value)) + "%"; };
    chanceSlider.setTooltip ("Probability that this step fires. Drag to change, double-click for 100%.");

    reverseButton.setButtonText ("Reverse");
    reverseButton.setClickingTogglesState (true);
    reverseButton.setTooltip ("Plays every hit of this step backwards.");

    repeatsCombo.onChange = [this] { sendEdit(); };
    sliceCombo.onChange = [this] { sendEdit(); };
    pitchCombo.onChange = [this] { sendEdit(); };
    chanceSlider.onValueChange = [this] { sendEdit(); };
    reverseButton.onClick = [this] { sendEdit(); };

    for (juce::Component* const child : std::initializer_list<juce::Component*> {
             &titleLabel, &repeatsLabel, &repeatsCombo, &sliceLabel, &sliceCombo, &pitchLabel, &pitchCombo,
             &reverseButton, &chanceLabel, &chanceSlider })
        addAndMakeVisible (child);

    setStep (0, shownStep);
}

void StepDetail::setStep (int index, const ratchet::Step& step)
{
    shownStep = step;
    titleLabel.setText ("Step " + juce::String (index + 1) + (step.on ? "" : " (off)"), juce::dontSendNotification);
    repeatsCombo.setSelectedId (repeatsItemId (step.repeats), juce::dontSendNotification);
    sliceCombo.setSelectedId (sliceItemId (step.sliceDivision), juce::dontSendNotification);
    pitchCombo.setSelectedId (pitchItemId (step.pitchSemitones), juce::dontSendNotification);
    chanceSlider.setValue (std::round (step.chance * 100.0f), juce::dontSendNotification);
    reverseButton.setToggleState (step.reverse, juce::dontSendNotification);
}

void StepDetail::sendEdit()
{
    shownStep = ratchet::Step { shownStep.on,
                                repeatsFromItemId (repeatsCombo.getSelectedId()),
                                sliceFromItemId (sliceCombo.getSelectedId()),
                                pitchFromItemId (pitchCombo.getSelectedId()),
                                reverseButton.getToggleState(),
                                static_cast<float> (chanceSlider.getValue() / 100.0) };

    if (onStepEdited != nullptr)
        onStepEdited (shownStep);
}

void StepDetail::paint (juce::Graphics& g)
{
    g.setColour (theme::background);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
}

void StepDetail::resized()
{
    juce::Rectangle<int> area = getLocalBounds().reduced (8, 3);
    const auto place = [&area] (juce::Component& component, int width)
    {
        component.setBounds (area.removeFromLeft (width));
        area.removeFromLeft (8);
    };

    place (titleLabel, 110);
    place (repeatsLabel, 56);
    place (repeatsCombo, 84);
    area.removeFromLeft (8);
    place (sliceLabel, 40);
    place (sliceCombo, 84);
    area.removeFromLeft (8);
    place (pitchLabel, 40);
    place (pitchCombo, 84);
    area.removeFromLeft (8);
    place (reverseButton, 80);
    area.removeFromLeft (8);
    place (chanceLabel, 52);
    place (chanceSlider, 110);
}

} // namespace ui
