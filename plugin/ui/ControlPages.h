#pragma once

// What goes where: the main controls, the tab pages and their rows, the plain-language
// descriptions, and which controls apply in which mode.

#include <memory>
#include <vector>

#include <juce_audio_utils/juce_audio_utils.h>

#include "ControlCells.h"
#include "dsp/Types.h"

namespace ui
{

/** One captioned row of controls. */
struct RowSpec
{
    const char* caption;
    std::vector<ControlSpec> controls;
};

/** The always-visible main controls. Slice (note value) and Slice (ms) share a place; only one shows. */
RowSpec mainControls();

std::vector<RowSpec> shapeRows();
std::vector<RowSpec> grainRows();
std::vector<RowSpec> sidechainRows();
std::vector<RowSpec> glitchRows();
std::vector<RowSpec> midiRows();

/** Parameter IDs of the Grain tab, which apply only in Grains mode. */
juce::StringArray grainParameterIds();

/** Parameter IDs of the Sidechain tab. */
juce::StringArray sidechainParameterIds();

/** One line saying what the sidechain mode does. */
juce::String sidechainModeDescription (ratchet::SidechainMode mode);

/** True when the sidechain control has an effect in the mode. */
bool sidechainControlApplies (ratchet::SidechainMode mode, const juce::String& parameterId);

/** The Grain tab's line for the engine mode. */
juce::String grainPageDescription (ratchet::EngineMode mode);

juce::String shapePageDescription();
juce::String glitchPageDescription();
juce::String midiPageDescription();

/** A tab page: a one-line description over captioned rows of controls. */
class ControlPage final : public juce::Component
{
public:
    ControlPage (juce::AudioProcessorValueTreeState& state, const juce::String& description, const std::vector<RowSpec>& rowSpecs);

    void setDescription (const juce::String& description);

    void resized() override;

private:
    juce::Label descriptionLabel;
    std::vector<std::unique_ptr<CellRow>> rows;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ControlPage)
};

/** Read-only legend of the MIDI note map and controllers. */
class MidiLegend final : public juce::Component
{
public:
    MidiLegend();

    void paint (juce::Graphics& g) override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiLegend)
};

/** The MIDI tab: description, the MIDI quantise control and the legend. */
class MidiPage final : public juce::Component
{
public:
    explicit MidiPage (juce::AudioProcessorValueTreeState& state);

    void resized() override;

private:
    juce::Label descriptionLabel;
    CellRow controls;
    MidiLegend legend;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiPage)
};

} // namespace ui
