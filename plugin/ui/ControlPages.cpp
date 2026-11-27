#include "ControlPages.h"

#include <array>
#include <utility>

#include "ParamIds.h"
#include "Theme.h"

namespace ui
{

namespace
{

constexpr int descriptionHeight = 22;
constexpr int pagePadding = 8;
constexpr int rowGap = 6;

} // namespace

RowSpec mainControls()
{
    return { "Main",
             {
                 { paramid::division, "Division", "How often the grid can fire an event, as a note value. Pattern steps fall on this grid.", choiceCellWidth },
                 { paramid::gate, "Gate", "How long one event lasts, from 1/16 to a whole note.", choiceCellWidth },
                 { paramid::slice, "Slice", "Length of the piece of audio that is repeated, as a note value. Short slices buzz.", choiceCellWidth },
                 { paramid::sliceMs, "Slice", "Length of the piece of audio that is repeated, in milliseconds. Below about 50 ms it becomes a pitched buzz.", choiceCellWidth },
                 { paramid::sync, "Sync", "On: Slice is a note value that follows the tempo. Off: Slice is set in milliseconds.", knobCellWidth },
                 { paramid::repeats, "Repeats", "Number of hits in one event.", knobCellWidth },
                 { paramid::curve, "Curve", "Spacing of the hits: positive speeds them up through the event, negative slows them down.", knobCellWidth },
                 { paramid::capture, "Capture", "Retro repeats the audio just before the event. Live records the audio from the event start, then repeats it.", choiceCellWidth },
                 { paramid::mode, "Mode", "Hits plays the slice as repeats one after another. Grains sprays overlapping grains from the slice (see the Grain tab).", choiceCellWidth },
             } };
}

std::vector<RowSpec> shapeRows()
{
    return {
        { "Each hit",
          {
              { paramid::gateLength, "Hit Length", "Share of each hit that sounds. Lower values give choppy, gated repeats.", knobCellWidth },
              { paramid::decay, "Decay", "Level drop from one hit to the next.", knobCellWidth },
              { paramid::pitchStep, "Pitch Step", "Pitch change from one hit to the next, in semitones. Positive rises.", knobCellWidth },
              { paramid::scan, "Scan", "Moves the slice start on every hit, forwards or backwards.", knobCellWidth },
              { paramid::reverse, "Reverse", "Chance that a hit plays backwards.", knobCellWidth },
          } },
        { "Feel and key",
          {
              { paramid::smooth, "Smooth", "Fade length at the edges of each hit. Raise it if you hear clicks.", knobCellWidth },
              { paramid::swing, "Swing", "Delays every second grid line for a shuffled feel.", knobCellWidth },
              { paramid::snapKey, "Snap Key", "Pitch Snap: tunes a buzzing millisecond slice to the nearest note of this key. Off disables it.", choiceCellWidth },
              { paramid::snapScale, "Snap Scale", "The scale Pitch Snap tunes to.", wideChoiceCellWidth },
          } },
    };
}

std::vector<RowSpec> grainRows()
{
    return {
        { "Grains",
          {
              { paramid::grainSize, "Size", "Length of each grain.", knobCellWidth },
              { paramid::density, "Density", "How many grains overlap at once.", knobCellWidth },
              { paramid::spray, "Spray", "Random start position of each grain inside the slice.", knobCellWidth },
              { paramid::pitchScatter, "Pitch Scatter", "Random pitch of each grain, up to this many semitones.", knobCellWidth },
              { paramid::window, "Window", "Envelope of each grain: Hann and Tukey are smooth, Pluck dies away, Swell fades in.", choiceCellWidth },
              { paramid::spread, "Spread", "Random stereo position of each grain.", knobCellWidth },
          } },
    };
}

std::vector<RowSpec> sidechainRows()
{
    return {
        { "Detector",
          {
              { paramid::scMode, "Mode", "What the sidechain key does. The line above explains the selected mode.", choiceCellWidth },
              { paramid::scThreshold, "Threshold", "Key level above which the detector reacts.", knobCellWidth },
              { paramid::scSens, "Sensitivity", "How small a jump in key level still counts as a hit. Trigger mode only.", knobCellWidth },
              { paramid::scHoldoff, "Holdoff", "Shortest time between two detected hits. Trigger mode only.", knobCellWidth },
              { paramid::scLowCut, "Low Cut", "Ignores key content below this frequency.", knobCellWidth },
              { paramid::scHighCut, "High Cut", "Ignores key content above this frequency. Around 150 Hz isolates a kick.", knobCellWidth },
              { paramid::scQuantise, "Quantise", "Delays each detected hit to the next 1/32 or 1/16. Trigger mode only.", choiceCellWidth },
              { paramid::scListen, "Key Listen", "Sends the filtered key to the output so you can set the filters by ear. Turn it off afterwards.", knobCellWidth },
          } },
        { "Modulate",
          {
              { paramid::modTarget1, "Target 1", "What the key level moves in Modulate mode.", choiceCellWidth },
              { paramid::modDepth1, "Depth 1", "How far the key moves target 1. Negative values move it the other way.", knobCellWidth },
              { paramid::modTarget2, "Target 2", "A second thing the key level moves in Modulate mode.", choiceCellWidth },
              { paramid::modDepth2, "Depth 2", "How far the key moves target 2. Negative values move it the other way.", knobCellWidth },
          } },
    };
}

std::vector<RowSpec> glitchRows()
{
    return {
        { "Degrade",
          {
              { paramid::crushBits, "Crush Bits", "Bit depth reached at the end of each event. 16 bit is clean.", knobCellWidth },
              { paramid::crushRate, "Crush Rate", "Sample-rate reduction reached at the end of each event. 1 is clean.", knobCellWidth },
              { paramid::filterType, "Filter", "Filter swept across each event: low-pass, high-pass or band-pass. Off disables it.", choiceCellWidth },
              { paramid::filterStart, "Filter Start", "Filter cutoff at the start of each event.", knobCellWidth },
              { paramid::filterEnd, "Filter End", "Filter cutoff at the end of each event.", knobCellWidth },
          } },
        { "Time and chance",
          {
              { paramid::tapeStop, "Tape Stop", "Slows playback towards a halt across each event.", knobCellWidth },
              { paramid::scatter, "Scatter", "Chance that a hit takes its slice from a random earlier spot in the last bar.", knobCellWidth },
              { paramid::feedback, "Feedback", "Feeds the output back into the recording, so repeats repeat themselves.", knobCellWidth },
              { paramid::seed, "Seed", "Picks a different, repeatable random sequence for chance, reverse and scatter.", knobCellWidth },
              { paramid::hold, "Hold", "Freezes the recording, so repeats keep using the same audio.", knobCellWidth },
          } },
    };
}

std::vector<RowSpec> midiRows()
{
    return {
        { "Notes",
          {
              { paramid::midiQuantise, "Quantise", "Delays each MIDI note-on to the next 1/32 or 1/16, for live playing. Leave it Off for notes drawn in the piano roll.", choiceCellWidth },
          } },
    };
}

juce::StringArray grainParameterIds()
{
    return { paramid::grainSize, paramid::density, paramid::spray, paramid::pitchScatter, paramid::window, paramid::spread };
}

juce::StringArray sidechainParameterIds()
{
    return { paramid::scMode, paramid::scThreshold, paramid::scSens, paramid::scHoldoff, paramid::scLowCut, paramid::scHighCut,
             paramid::scQuantise, paramid::scListen, paramid::modTarget1, paramid::modDepth1, paramid::modTarget2, paramid::modDepth2 };
}

juce::String sidechainModeDescription (ratchet::SidechainMode mode)
{
    switch (mode)
    {
        case ratchet::SidechainMode::off:      return "Off: the sidechain is not used. With nothing routed, the other modes listen to this track itself.";
        case ratchet::SidechainMode::trigger:  return "Trigger: every hit in the key fires a ratchet event, optionally quantised to the grid. The step pattern is not used.";
        case ratchet::SidechainMode::gate:     return "Gate: grid events fire only while the key is above Threshold.";
        case ratchet::SidechainMode::duck:     return "Duck: grid events are held back while the key is above Threshold, so stutters fill the gaps.";
        case ratchet::SidechainMode::modulate: return "Modulate: the key level moves up to two targets. The Filter target needs a filter type chosen on the Glitch tab.";
        case ratchet::SidechainMode::capture:  return "Capture: the repeats use the sidechain audio instead of this track, for example drum stutters on a vocal.";
    }

    jassertfalse;
    return {};
}

bool sidechainControlApplies (ratchet::SidechainMode mode, const juce::String& parameterId)
{
    using ratchet::SidechainMode;

    if (parameterId == paramid::scMode)
        return true;

    if (mode == SidechainMode::off)
        return false;

    if (parameterId == paramid::scSens || parameterId == paramid::scHoldoff || parameterId == paramid::scQuantise)
        return mode == SidechainMode::trigger;

    if (parameterId == paramid::modTarget1 || parameterId == paramid::modDepth1 || parameterId == paramid::modTarget2
        || parameterId == paramid::modDepth2)
        return mode == SidechainMode::modulate;

    if (parameterId == paramid::scThreshold || parameterId == paramid::scLowCut || parameterId == paramid::scHighCut)
        return mode != SidechainMode::capture;

    return true;
}

juce::String grainPageDescription (ratchet::EngineMode mode)
{
    return mode == ratchet::EngineMode::grains
               ? "Grains mode: each event sprays overlapping grains drawn from the slice."
               : "These controls work only when Mode is Grains. Switch Mode in the main controls above to use them.";
}

juce::String shapePageDescription() { return "How each hit sounds, how the grid feels, and Pitch Snap for buzzing slices."; }

juce::String glitchPageDescription() { return "Effects that change across each event, plus chance, feedback and freezing."; }

juce::String midiPageDescription()
{
    return "Route a MIDI track to Ratchet: a note fires an event for as long as it is held, and its velocity sets the wet level.";
}

//==============================================================================
ControlPage::ControlPage (juce::AudioProcessorValueTreeState& state, const juce::String& description, const std::vector<RowSpec>& rowSpecs)
{
    styleCaption (descriptionLabel, description, juce::Justification::centredLeft);
    descriptionLabel.setFont (theme::plainFont (theme::bodyHeight));
    addAndMakeVisible (descriptionLabel);

    for (const RowSpec& spec : rowSpecs)
    {
        rows.push_back (std::make_unique<CellRow> (state, spec.caption, spec.controls));
        addAndMakeVisible (*rows.back());
    }
}

void ControlPage::setDescription (const juce::String& description) { descriptionLabel.setText (description, juce::dontSendNotification); }

void ControlPage::resized()
{
    juce::Rectangle<int> area = getLocalBounds().reduced (pagePadding, pagePadding / 2);
    descriptionLabel.setBounds (area.removeFromTop (descriptionHeight));
    area.removeFromTop (rowGap);

    for (const auto& row : rows)
    {
        row->setBounds (area.removeFromTop (cellHeight));
        area.removeFromTop (rowGap);
    }
}

//==============================================================================
namespace
{

using LegendLine = std::pair<const char*, const char*>;

constexpr std::array<LegendLine, 4> noteLines { {
    { "24, 26, 28", "Hold, Reverse, Tape stop, while held" },
    { "36 to 47, white keys", "Loop a slice of 1/2, 1/4, 1/8, 1/16, 1/32, 1/64 or 1/128" },
    { "36 to 47, black keys", "Loop a slice of 1/4T, 1/8T, 1/16T, 1/32T or 1/64T" },
    { "48 to 63", "Fire factory preset 1 to 16 without changing the panel" },
} };

constexpr std::array<LegendLine, 3> controllerLines { {
    { "CC1 mod wheel", "Moves the slice length" },
    { "Pitch bend", "Shifts the repeats up or down by up to 12 semitones" },
    { "CC64 sustain", "Engages Hold" },
} };

constexpr int legendLineHeight = 18;
constexpr int legendKeyWidth = 150;

template <std::size_t size>
juce::Rectangle<int> drawLegendBlock (juce::Graphics& g, juce::Rectangle<int> area, const char* heading,
                                      const std::array<LegendLine, size>& lines)
{
    g.setFont (theme::boldFont (theme::captionHeight));
    g.setColour (theme::text);
    g.drawText (heading, area.removeFromTop (legendLineHeight), juce::Justification::centredLeft, false);

    for (const LegendLine& line : lines)
    {
        juce::Rectangle<int> row = area.removeFromTop (legendLineHeight);
        g.setFont (theme::plainFont (theme::captionHeight));
        g.setColour (theme::accent);
        g.drawText (line.first, row.removeFromLeft (legendKeyWidth), juce::Justification::centredLeft, false);
        g.setColour (theme::mutedText);
        g.drawText (line.second, row, juce::Justification::centredLeft, true);
    }

    return area;
}

} // namespace

MidiLegend::MidiLegend() { setInterceptsMouseClicks (false, false); }

void MidiLegend::paint (juce::Graphics& g)
{
    juce::Rectangle<int> area = getLocalBounds();
    area = drawLegendBlock (g, area, "Note map (MIDI note numbers)", noteLines);
    area.removeFromTop (8);
    drawLegendBlock (g, area, "Controllers (any channel)", controllerLines);
}

MidiPage::MidiPage (juce::AudioProcessorValueTreeState& state)
    : controls (state, midiRows().front().caption, midiRows().front().controls)
{
    styleCaption (descriptionLabel, midiPageDescription(), juce::Justification::centredLeft);
    descriptionLabel.setFont (theme::plainFont (theme::bodyHeight));
    addAndMakeVisible (descriptionLabel);
    addAndMakeVisible (controls);
    addAndMakeVisible (legend);
}

void MidiPage::resized()
{
    juce::Rectangle<int> area = getLocalBounds().reduced (pagePadding, pagePadding / 2);
    descriptionLabel.setBounds (area.removeFromTop (descriptionHeight));
    area.removeFromTop (rowGap);
    controls.setBounds (area.removeFromLeft (rowCaptionWidth + choiceCellWidth).withHeight (cellHeight));
    area.removeFromLeft (32);
    legend.setBounds (area);
}

} // namespace ui
