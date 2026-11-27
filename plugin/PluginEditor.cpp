#include "PluginEditor.h"

#include <array>
#include <atomic>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>

#include "ParamIds.h"
#include "PluginProcessor.h"
#include "ui/ControlCells.h"
#include "ui/ControlPages.h"
#include "ui/PresetBar.h"
#include "ui/StepPattern.h"
#include "ui/Theme.h"
#include "ui/WaveformStrip.h"

namespace
{

constexpr int editorWidth = 940;
constexpr int editorHeight = 656;
constexpr int margin = 12;
constexpr int headerHeight = 56;
constexpr int waveformHeight = 90;
constexpr int stepRowHeight = 50;
constexpr int stepDetailHeight = 32;
constexpr int lengthControlWidth = 150;
constexpr int mainPanelHeight = 108;
constexpr int tabBarDepth = 30;
constexpr int sectionGap = 8;
constexpr int refreshRateHz = 30;
constexpr std::size_t framesPerPoll = 64;

/** The tab pages in order. */
enum class Tab { shape, grain, sidechain, glitch, midi };

/** The current index of a choice parameter, or 0/1 for a bool. */
int choiceIndex (juce::AudioProcessorValueTreeState& state, const char* parameterId)
{
    std::atomic<float>* const value = state.getRawParameterValue (parameterId);

    if (value == nullptr)
        throw std::invalid_argument (std::string ("The editor reads an unknown parameter ID '") + parameterId + "'");

    return juce::roundToInt (value->load());
}

/** The component whose ID is id; a missing ID is a programming error in the editor layout. */
juce::Component& requireComponent (juce::Component& root, const juce::String& id)
{
    juce::Component* const found = ui::findComponentWithId (root, id);

    if (found == nullptr)
        throw std::logic_error ("The editor has no control for parameter ID '" + id.toStdString() + "'");

    return *found;
}

juce::StringArray divisionNamesOf (juce::AudioProcessorValueTreeState& state)
{
    const auto* const slice = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (paramid::slice));

    if (slice == nullptr)
        throw std::logic_error ("The slice parameter is expected to be a choice parameter");

    return slice->choices;
}

class RatchetEditor final : public juce::AudioProcessorEditor,
                            private juce::ChangeListener,
                            private juce::Timer
{
public:
    explicit RatchetEditor (RatchetProcessor& processorToUse)
        : juce::AudioProcessorEditor (processorToUse),
          ratchetProcessor (processorToUse),
          state (processorToUse.getValueTreeState()),
          tooltipWindow (this, 600),
          presetBar (processorToUse),
          stepDetail (divisionNamesOf (processorToUse.getValueTreeState())),
          mainRow (processorToUse.getValueTreeState(), ui::mainControls().caption, ui::mainControls().controls),
          tabs (juce::TabbedButtonBar::TabsAtTop),
          pattern (processorToUse.getPattern()),
          selectedStep (0),
          history (ui::emptyFrameHistory()),
          pollBuffer {}
    {
        stepRow.onStepClicked = [this] (int index) { toggleAndSelectStep (index); };
        stepRow.onStepSelected = [this] (int index) { selectStep (index); };
        stepDetail.onStepEdited = [this] (const ratchet::Step& step) { commitPattern (ui::withStep (pattern, selectedStep, step)); };

        ui::styleCaption (lengthLabel, "Length", juce::Justification::centredRight);
        lengthSlider.setSliderStyle (juce::Slider::IncDecButtons);
        lengthSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 36, 26);
        lengthSlider.setRange (1.0, static_cast<double> (ratchet::maxPatternSteps), 1.0);
        lengthSlider.setTooltip ("Number of steps the pattern plays before it starts again (1 to 32).");
        lengthSlider.onValueChange = [this] { commitPattern (ui::withLength (pattern, juce::roundToInt (lengthSlider.getValue()))); };

        juce::AudioProcessorValueTreeState& apvts = processorToUse.getValueTreeState();
        tabs.setTabBarDepth (tabBarDepth);
        tabs.setOutline (0);
        tabs.setIndent (0);
        shapePage = new ui::ControlPage (apvts, ui::shapePageDescription(), ui::shapeRows());
        addPage ("Shape", shapePage);
        grainPage = new ui::ControlPage (apvts, ui::grainPageDescription (ratchet::EngineMode::hits), ui::grainRows());
        addPage ("Grain", grainPage);
        sidechainPage = new ui::ControlPage (apvts, ui::sidechainModeDescription (ratchet::SidechainMode::off), ui::sidechainRows());
        addPage ("Sidechain", sidechainPage);
        glitchPage = new ui::ControlPage (apvts, ui::glitchPageDescription(), ui::glitchRows());
        addPage ("Glitch", glitchPage);
        addPage ("MIDI", new ui::MidiPage (apvts));
        tabs.setCurrentTabIndex (static_cast<int> (Tab::shape));

        for (juce::Component* const child : std::initializer_list<juce::Component*> {
                 &presetBar, &waveform, &stepRow, &lengthLabel, &lengthSlider, &stepDetail, &mainRow, &tabs })
            addAndMakeVisible (child);

        // Set after the children are added, so the change reaches every child and widgets that
        // build parts from the look-and-feel (slider text boxes) rebuild them with this one.
        setLookAndFeel (&lookAndFeel);

        setSize (editorWidth, editorHeight);
        showPattern();
        updateDependentControls();

        ratchetProcessor.addChangeListener (this);
        startTimerHz (refreshRateHz);
    }

    ~RatchetEditor() override
    {
        stopTimer();
        ratchetProcessor.removeChangeListener (this);
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (ui::theme::background);
        g.setColour (ui::theme::panel);
        g.fillRoundedRectangle (mainPanelBounds().toFloat(), 4.0f);
    }

    void resized() override
    {
        juce::Rectangle<int> area = getLocalBounds();
        presetBar.setBounds (area.removeFromTop (headerHeight));
        area.reduce (margin, 0);
        area.removeFromTop (sectionGap + 2);

        waveform.setBounds (area.removeFromTop (waveformHeight));
        area.removeFromTop (sectionGap);

        juce::Rectangle<int> steps = area.removeFromTop (stepRowHeight);
        juce::Rectangle<int> lengthArea = steps.removeFromRight (lengthControlWidth).withTrimmedTop (14).withHeight (28);
        lengthSlider.setBounds (lengthArea.removeFromRight (96));
        lengthLabel.setBounds (lengthArea.withTrimmedRight (6));
        stepRow.setBounds (steps.withTrimmedRight (12));
        area.removeFromTop (4);

        stepDetail.setBounds (area.removeFromTop (stepDetailHeight));
        area.removeFromTop (sectionGap + 2);

        mainRow.setBounds (area.removeFromTop (mainPanelHeight).reduced (8, 6).withHeight (ui::cellHeight));
        area.removeFromTop (sectionGap + 2);

        tabs.setBounds (area.withTrimmedBottom (margin));
    }

private:
    /** Adds a tab page owned by tabs. The page carries the look-and-feel itself because tabs
        parents only the page on show. */
    void addPage (const juce::String& name, juce::Component* page)
    {
        page->setLookAndFeel (&lookAndFeel);
        tabs.addTab (name, ui::theme::panel, page, true);
    }

    juce::Rectangle<int> mainPanelBounds() const { return mainRow.getBounds().expanded (8, 6); }

    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        pattern = ratchetProcessor.getPattern();
        showPattern();
        presetBar.refresh();
        updateDependentControls();
    }

    void timerCallback() override
    {
        int popped = 0;

        do
        {
            popped = ratchetProcessor.popDisplayFrames (pollBuffer);
            history = ui::appendFrames (history, std::span<const ratchet::DisplayFrame> (pollBuffer).first (static_cast<std::size_t> (popped)));

            if (popped > 0)
            {
                waveform.setHistory (history);
                stepRow.setPlayheadStep (ui::frameAtAge (history, 0).step);
            }
        }
        while (popped == static_cast<int> (pollBuffer.size()));

        updateDependentControls();
    }

    void showPattern()
    {
        stepRow.setPattern (pattern);
        stepRow.setSelectedStep (selectedStep);
        stepDetail.setStep (selectedStep, pattern.steps[static_cast<std::size_t> (selectedStep)]);
        lengthSlider.setValue (pattern.length, juce::dontSendNotification);
    }

    void commitPattern (const ratchet::Pattern& newPattern)
    {
        pattern = newPattern;
        ratchetProcessor.setPattern (pattern);
        showPattern();
    }

    void toggleAndSelectStep (int index)
    {
        selectedStep = index;
        commitPattern (ui::withStepToggled (pattern, index));
    }

    void selectStep (int index)
    {
        selectedStep = index;
        showPattern();
    }

    /** Shows, hides, enables and describes controls whose meaning depends on other parameters.
        Polled, so host automation and preset loads are followed without parameter listeners. */
    void updateDependentControls()
    {
        const bool sync = choiceIndex (state, paramid::sync) != 0;
        juce::Component& noteSlice = requireComponent (mainRow, paramid::slice);
        juce::Component& msSlice = requireComponent (mainRow, paramid::sliceMs);

        if (noteSlice.isVisible() != sync || msSlice.isVisible() == sync)
        {
            noteSlice.setVisible (sync);
            msSlice.setVisible (! sync);
            mainRow.resized();
        }

        const auto engineMode = static_cast<ratchet::EngineMode> (choiceIndex (state, paramid::mode));
        grainPage->setDescription (ui::grainPageDescription (engineMode));

        for (const juce::String& id : ui::grainParameterIds())
            requireComponent (*grainPage, id).setEnabled (engineMode == ratchet::EngineMode::grains);

        const auto sidechainMode = static_cast<ratchet::SidechainMode> (choiceIndex (state, paramid::scMode));
        sidechainPage->setDescription (ui::sidechainModeDescription (sidechainMode));

        for (const juce::String& id : ui::sidechainParameterIds())
            requireComponent (*sidechainPage, id).setEnabled (ui::sidechainControlApplies (sidechainMode, id));

        // In Trigger mode the key's hits fire the events, so the pattern is shown dimmed.
        const float patternAlpha = sidechainMode == ratchet::SidechainMode::trigger ? 0.35f : 1.0f;
        stepRow.setAlpha (patternAlpha);
        stepDetail.setAlpha (patternAlpha);

        const bool filterOn = choiceIndex (state, paramid::filterType) != 0;
        requireComponent (*glitchPage, paramid::filterStart).setEnabled (filterOn);
        requireComponent (*glitchPage, paramid::filterEnd).setEnabled (filterOn);
        requireComponent (*shapePage, paramid::snapScale).setEnabled (choiceIndex (state, paramid::snapKey) != 0);
    }

    RatchetProcessor& ratchetProcessor;
    juce::AudioProcessorValueTreeState& state;
    ui::RatchetLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltipWindow;

    ui::PresetBar presetBar;
    ui::WaveformStrip waveform;
    ui::StepRow stepRow;
    juce::Label lengthLabel;
    juce::Slider lengthSlider;
    ui::StepDetail stepDetail;
    ui::CellRow mainRow;
    juce::TabbedComponent tabs;
    // The pages are owned by tabs, which parents only the page on show; these pointers
    // reach the hidden ones.
    ui::ControlPage* shapePage = nullptr;
    ui::ControlPage* grainPage = nullptr;
    ui::ControlPage* sidechainPage = nullptr;
    ui::ControlPage* glitchPage = nullptr;

    ratchet::Pattern pattern;
    int selectedStep;
    ui::FrameHistory history;
    std::array<ratchet::DisplayFrame, framesPerPoll> pollBuffer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RatchetEditor)
};

} // namespace

juce::AudioProcessorEditor* createRatchetEditor (RatchetProcessor& processor)
{
    return new RatchetEditor (processor);
}
