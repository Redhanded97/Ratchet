#include "Theme.h"

namespace ui::theme
{

juce::Font plainFont (float height) { return juce::Font (juce::FontOptions (height)); }

juce::Font boldFont (float height) { return juce::Font (juce::FontOptions (height, juce::Font::bold)); }

} // namespace ui::theme

namespace ui
{

namespace
{

constexpr float cornerRadius = 4.0f;
constexpr float disabledAlpha = 0.35f;

} // namespace

RatchetLookAndFeel::RatchetLookAndFeel()
    : juce::LookAndFeel_V4 (juce::LookAndFeel_V4::ColourScheme (
          theme::background, theme::widget, theme::panel, theme::outline, theme::text,
          theme::accent, theme::onAccent, theme::accent, theme::text))
{
    using namespace theme;

    setColour (juce::ResizableWindow::backgroundColourId, background);

    setColour (juce::Label::textColourId, text);

    setColour (juce::Slider::rotarySliderFillColourId, accent);
    setColour (juce::Slider::rotarySliderOutlineColourId, widget);
    setColour (juce::Slider::thumbColourId, text);
    setColour (juce::Slider::trackColourId, juce::Colour (0xff4d5563));
    setColour (juce::Slider::backgroundColourId, widget);
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, accent.withAlpha (0.4f));

    setColour (juce::TextButton::buttonColourId, widget);
    setColour (juce::TextButton::buttonOnColourId, accent);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, onAccent);

    setColour (juce::ComboBox::backgroundColourId, widget);
    setColour (juce::ComboBox::outlineColourId, outline);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, mutedText);
    setColour (juce::ComboBox::focusedOutlineColourId, accent);

    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::headerTextColourId, mutedText);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent);
    setColour (juce::PopupMenu::highlightedTextColourId, onAccent);

    setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xff2f343d));
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, outline);

    setColour (juce::TabbedComponent::backgroundColourId, panel);
    setColour (juce::TabbedComponent::outlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TabbedButtonBar::tabTextColourId, mutedText);
    setColour (juce::TabbedButtonBar::frontTextColourId, text);

    setColour (juce::AlertWindow::backgroundColourId, panel);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::AlertWindow::outlineColourId, outline);

    setColour (juce::TextEditor::backgroundColourId, widget);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, outline);
    setColour (juce::TextEditor::focusedOutlineColourId, accent);
    setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.4f));
    setColour (juce::CaretComponent::caretColourId, text);
}

void RatchetLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider& slider)
{
    const float alpha = slider.isEnabled() ? 1.0f : disabledAlpha;
    const juce::Rectangle<float> area = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (3.0f);
    const float diameter = juce::jmin (area.getWidth(), area.getHeight());
    const juce::Rectangle<float> knob = area.withSizeKeepingCentre (diameter, diameter);
    const float trackWidth = 3.5f;
    const float arcRadius = diameter * 0.5f - trackWidth * 0.5f;
    const juce::Point<float> centre = knob.getCentre();
    const float valueAngle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

    juce::Path track;
    track.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour (theme::outline.withMultipliedAlpha (alpha));
    g.strokePath (track, juce::PathStrokeType (trackWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Bipolar ranges (a negative start) fill from the centre, the rest from the start.
    const bool bipolar = slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0;
    const float fillStart = bipolar ? (rotaryStartAngle + rotaryEndAngle) * 0.5f : rotaryStartAngle;

    if (! juce::approximatelyEqual (fillStart, valueAngle))
    {
        juce::Path fill;
        fill.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, juce::jmin (fillStart, valueAngle),
                            juce::jmax (fillStart, valueAngle), true);
        g.setColour (theme::accent.withMultipliedAlpha (alpha));
        g.strokePath (fill, juce::PathStrokeType (trackWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const float bodyRadius = arcRadius - trackWidth - 2.0f;
    g.setColour (theme::widget.withMultipliedAlpha (alpha));
    g.fillEllipse (juce::Rectangle<float> (bodyRadius * 2.0f, bodyRadius * 2.0f).withCentre (centre));

    const juce::Point<float> tip = centre.getPointOnCircumference (bodyRadius - 2.0f, valueAngle);
    const juce::Point<float> base = centre.getPointOnCircumference (bodyRadius * 0.35f, valueAngle);
    g.setColour (theme::text.withMultipliedAlpha (alpha));
    g.drawLine ({ base, tip }, 2.5f);
}

void RatchetLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& backgroundColour,
                                               bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown)
{
    const juce::Rectangle<float> area = button.getLocalBounds().toFloat().reduced (0.5f);
    const bool lit = button.getToggleState();
    juce::Colour fill = backgroundColour;

    if (! lit && (shouldDrawButtonAsHighlighted || shouldDrawButtonAsDown))
        fill = shouldDrawButtonAsDown ? theme::outline : theme::widgetHover;

    if (! button.isEnabled())
        fill = fill.withMultipliedAlpha (disabledAlpha);

    g.setColour (fill);
    g.fillRoundedRectangle (area, cornerRadius);

    if (! lit)
    {
        g.setColour (theme::outline.withMultipliedAlpha (button.isEnabled() ? 1.0f : disabledAlpha));
        g.drawRoundedRectangle (area, cornerRadius, 1.0f);
    }
}

juce::Font RatchetLookAndFeel::getTextButtonFont (juce::TextButton&, int) { return theme::plainFont (theme::bodyHeight); }

juce::Font RatchetLookAndFeel::getComboBoxFont (juce::ComboBox&) { return theme::plainFont (theme::bodyHeight); }

juce::Font RatchetLookAndFeel::getPopupMenuFont() { return theme::plainFont (theme::bodyHeight); }

juce::Label* RatchetLookAndFeel::createSliderTextBox (juce::Slider& slider)
{
    juce::Label* const label = juce::LookAndFeel_V4::createSliderTextBox (slider);
    label->setFont (theme::plainFont (theme::captionHeight));
    label->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    label->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    return label;
}

int RatchetLookAndFeel::getTabButtonBestWidth (juce::TabBarButton& button, int)
{
    return juce::roundToInt (juce::GlyphArrangement::getStringWidth (theme::boldFont (theme::bodyHeight),
                                                                    button.getButtonText())) + 44;
}

void RatchetLookAndFeel::drawTabButton (juce::TabBarButton& button, juce::Graphics& g, bool isMouseOver, bool)
{
    const juce::Rectangle<int> area = button.getLocalBounds();
    const bool front = button.isFrontTab();

    g.setColour (front ? theme::panel : (isMouseOver ? theme::widgetHover : theme::background));
    g.fillRect (area);

    if (front)
    {
        g.setColour (theme::accent);
        g.fillRect (area.withHeight (3));
    }

    g.setColour (front ? theme::text : theme::mutedText);
    g.setFont (front ? theme::boldFont (theme::bodyHeight) : theme::plainFont (theme::bodyHeight));
    g.drawText (button.getButtonText(), area, juce::Justification::centred, false);
}

void RatchetLookAndFeel::drawTabbedButtonBarBackground (juce::TabbedButtonBar&, juce::Graphics&) {}

void RatchetLookAndFeel::drawTabAreaBehindFrontButton (juce::TabbedButtonBar&, juce::Graphics&, int, int) {}

juce::Font RatchetLookAndFeel::getAlertWindowTitleFont() { return theme::boldFont (17.0f); }

juce::Font RatchetLookAndFeel::getAlertWindowMessageFont() { return theme::plainFont (theme::bodyHeight); }

juce::Font RatchetLookAndFeel::getAlertWindowFont() { return theme::plainFont (theme::bodyHeight); }

} // namespace ui
