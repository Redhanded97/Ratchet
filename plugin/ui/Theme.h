#pragma once

// Colours, fonts and the look-and-feel of the Ratchet editor: a restrained dark theme
// on juce::LookAndFeel_V4 with a single accent colour.

#include <juce_audio_utils/juce_audio_utils.h>

namespace ui::theme
{

inline const juce::Colour background { 0xff15171b };
inline const juce::Colour panel { 0xff1e2127 };
inline const juce::Colour widget { 0xff2b2f37 };
inline const juce::Colour widgetHover { 0xff353a44 };
inline const juce::Colour outline { 0xff3d434e };
inline const juce::Colour text { 0xffe8eaed };
inline const juce::Colour mutedText { 0xffa5acb8 };
inline const juce::Colour accent { 0xffffa143 };
inline const juce::Colour onAccent { 0xff15171b };
inline const juce::Colour neutralWave { 0xff6f7784 };

inline constexpr float captionHeight = 13.0f;
inline constexpr float bodyHeight = 14.0f;
inline constexpr float titleHeight = 22.0f;

/** The editor's regular font at a pixel height. */
juce::Font plainFont (float height);

/** The editor's bold font at a pixel height. */
juce::Font boldFont (float height);

} // namespace ui::theme

namespace ui
{

/** Flat dark styling for every JUCE widget the editor uses. */
class RatchetLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    RatchetLookAndFeel();

    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider& slider) override;

    void drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;

    juce::Font getTextButtonFont (juce::TextButton& button, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox& box) override;
    juce::Font getPopupMenuFont() override;
    juce::Label* createSliderTextBox (juce::Slider& slider) override;

    int getTabButtonBestWidth (juce::TabBarButton& button, int tabDepth) override;
    void drawTabButton (juce::TabBarButton& button, juce::Graphics& g, bool isMouseOver, bool isMouseDown) override;
    void drawTabbedButtonBarBackground (juce::TabbedButtonBar& bar, juce::Graphics& g) override;
    void drawTabAreaBehindFrontButton (juce::TabbedButtonBar& bar, juce::Graphics& g, int w, int h) override;

    juce::Font getAlertWindowTitleFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowFont() override;
};

} // namespace ui
