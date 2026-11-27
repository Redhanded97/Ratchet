#include "Parameters.h"

#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "ParamIds.h"

namespace shell
{

namespace
{

// ---- Choice lists ----------------------------------------------------------
// Each list is in the order of the matching enum in dsp/Types.h, so a choice index
// converts to the enum with a static_cast.

constexpr std::array<const char*, 8> gateChoiceNames { "1/16", "1/8", "3/16", "1/4", "3/8", "1/2", "3/4", "1/1" };
constexpr std::array<const char*, 2> captureNames { "Retro", "Live" };
constexpr std::array<const char*, 2> modeNames { "Hits", "Grains" };
constexpr std::array<const char*, 13> snapKeyNames { "Off", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
constexpr std::array<const char*, 8> snapScaleNames { "Chromatic", "Major", "Minor", "Major Pentatonic",
                                                      "Minor Pentatonic", "Blues", "Dorian", "Mixolydian" };
constexpr std::array<const char*, 4> windowNames { "Hann", "Tukey", "Pluck", "Swell" };
constexpr std::array<const char*, 6> scModeNames { "Off", "Trigger", "Gate", "Duck", "Modulate", "Capture" };
constexpr std::array<const char*, 3> quantiseNames { "Off", "1/32", "1/16" };
constexpr std::array<const char*, 6> modTargetNames { "None", "Repeats", "Slice", "Mix", "Filter", "Crush" };
constexpr std::array<const char*, 4> filterTypeNames { "Off", "LP", "HP", "BP" };

static_assert (gateChoiceNames.size() == gateChoiceQuarters.size());

constexpr std::array<const char*, numParameters> parameterIds {
    paramid::division, paramid::gate, paramid::slice, paramid::sliceMs, paramid::sync, paramid::repeats,
    paramid::curve, paramid::gateLength, paramid::decay, paramid::pitchStep,
    paramid::scan, paramid::reverse, paramid::capture, paramid::smooth, paramid::swing, paramid::mode,
    paramid::snapKey, paramid::snapScale,
    paramid::grainSize, paramid::density, paramid::spray, paramid::pitchScatter, paramid::window, paramid::spread,
    paramid::scMode, paramid::scThreshold, paramid::scSens, paramid::scHoldoff, paramid::scLowCut,
    paramid::scHighCut, paramid::scQuantise, paramid::scListen,
    paramid::midiQuantise,
    paramid::modTarget1, paramid::modDepth1, paramid::modTarget2, paramid::modDepth2,
    paramid::crushBits, paramid::crushRate, paramid::filterType, paramid::filterStart, paramid::filterEnd,
    paramid::tapeStop, paramid::scatter, paramid::feedback,
    paramid::seed, paramid::hold, paramid::mix, paramid::bypass
};

constexpr int parameterVersionHint = 1;

template <std::size_t size>
juce::StringArray toStringArray (const std::array<const char*, size>& names)
{
    juce::StringArray result;

    for (const char* name : names)
        result.add (name);

    return result;
}

/** "1/16", "1/16." (dotted), "1/16T" (triplet) in ratchet division-index order. */
juce::StringArray divisionNames()
{
    juce::StringArray result;

    for (int denominatorIndex = 0; denominatorIndex < ratchet::numDivisionDenominators; ++denominatorIndex)
    {
        const juce::String straight = "1/" + juce::String (1 << denominatorIndex);
        result.add (straight);
        result.add (straight + ".");
        result.add (straight + "T");
    }

    jassert (result.size() == ratchet::numDivisions);
    return result;
}

// ---- Value to text ---------------------------------------------------------

juce::String signPrefix (float value) { return value > 0.0f ? "+" : ""; }

juce::String percentText (float value, int) { return juce::String (juce::roundToInt (value)) + "%"; }
juce::String signedPercentText (float value, int) { return signPrefix (value) + percentText (value, 0); }
juce::String millisecondsText (float value, int)
{
    return (value < 10.0f ? juce::String (value, 1) : juce::String (juce::roundToInt (value))) + " ms";
}
juce::String hertzText (float value, int)
{
    if (value < 1000.0f)
        return juce::String (juce::roundToInt (value)) + " Hz";

    return juce::String (value / 1000.0f, value < 10000.0f ? 2 : 1) + " kHz";
}
juce::String decibelText (float value, int) { return juce::String (value, 1) + " dB"; }
juce::String curveText (float value, int) { return signPrefix (value) + juce::String (value, 2); }
juce::String semitoneText (float value, int) { return juce::String (value, 1) + " st"; }
juce::String densityText (float value, int) { return juce::String (value, 1) + "x"; }
juce::String signedSemitoneText (int value, int) { return signPrefix (static_cast<float> (value)) + juce::String (value) + " st"; }
juce::String bitsText (int value, int) { return juce::String (value) + " bit"; }
juce::String rateDivisorText (int value, int) { return juce::String (juce::CharPointer_UTF8 ("\xc3\xb7")) + juce::String (value); }

// ---- Text to value ---------------------------------------------------------

float parseNumber (const juce::String& text) { return text.retainCharacters ("0123456789.-+").getFloatValue(); }
int parseInteger (const juce::String& text) { return juce::roundToInt (parseNumber (text)); }
float parseHertz (const juce::String& text) { return parseNumber (text) * (text.containsIgnoreCase ("k") ? 1000.0f : 1.0f); }

// ---- Ranges ----------------------------------------------------------------

juce::NormalisableRange<float> linearRange (float start, float end) { return { start, end }; }

juce::NormalisableRange<float> skewedRange (float start, float end, float centre)
{
    juce::NormalisableRange<float> range { start, end };
    range.setSkewForCentre (centre);
    return range;
}

/** Exact logarithmic mapping, for frequencies. */
juce::NormalisableRange<float> logarithmicRange (float start, float end)
{
    return { start, end,
             [] (float rangeStart, float rangeEnd, float proportion) { return rangeStart * std::pow (rangeEnd / rangeStart, proportion); },
             [] (float rangeStart, float rangeEnd, float value) { return std::log (value / rangeStart) / std::log (rangeEnd / rangeStart); } };
}

// ---- Parameter factories ---------------------------------------------------

using FloatToText = std::function<juce::String (float, int)>;
using TextToFloat = std::function<float (const juce::String&)>;
using IntToText = std::function<juce::String (int, int)>;
using TextToInt = std::function<int (const juce::String&)>;
using ParameterList = std::vector<std::unique_ptr<juce::RangedAudioParameter>>;

juce::ParameterID makeId (ParamIndex index) { return { parameterId (index), parameterVersionHint }; }

std::unique_ptr<juce::RangedAudioParameter> makeFloat (ParamIndex index, const juce::String& name,
                                                       juce::NormalisableRange<float> range, float defaultValue,
                                                       FloatToText toText, TextToFloat fromText)
{
    return std::make_unique<juce::AudioParameterFloat> (makeId (index), name, std::move (range), defaultValue,
                                                        juce::AudioParameterFloatAttributes()
                                                            .withStringFromValueFunction (std::move (toText))
                                                            .withValueFromStringFunction (std::move (fromText)));
}

std::unique_ptr<juce::RangedAudioParameter> makePercent (ParamIndex index, const juce::String& name,
                                                         float start, float end, float defaultValue)
{
    return makeFloat (index, name, linearRange (start, end), defaultValue,
                      start < 0.0f ? FloatToText (signedPercentText) : FloatToText (percentText), parseNumber);
}

std::unique_ptr<juce::RangedAudioParameter> makeInt (ParamIndex index, const juce::String& name,
                                                     int minimum, int maximum, int defaultValue, IntToText toText)
{
    return std::make_unique<juce::AudioParameterInt> (makeId (index), name, minimum, maximum, defaultValue,
                                                      juce::AudioParameterIntAttributes()
                                                          .withStringFromValueFunction (std::move (toText))
                                                          .withValueFromStringFunction (parseInteger));
}

std::unique_ptr<juce::RangedAudioParameter> makeChoice (ParamIndex index, const juce::String& name,
                                                        const juce::StringArray& choices, int defaultIndex)
{
    return std::make_unique<juce::AudioParameterChoice> (makeId (index), name, choices, defaultIndex,
                                                         juce::AudioParameterChoiceAttributes());
}

std::unique_ptr<juce::RangedAudioParameter> makeBool (ParamIndex index, const juce::String& name, bool defaultValue)
{
    return std::make_unique<juce::AudioParameterBool> (makeId (index), name, defaultValue,
                                                       juce::AudioParameterBoolAttributes());
}

juce::String plainIntText (int value, int) { return juce::String (value); }

/** Every parameter with its range, default and text conversion. Ranges follow the
    Parameters table of the design spec. */
ParameterList createParameters()
{
    using P = ParamIndex;
    ParameterList list;

    list.push_back (makeChoice (P::division, "Division", divisionNames(), ratchet::defaultDivisionIndex));
    list.push_back (makeChoice (P::gate, "Gate", toStringArray (gateChoiceNames), defaultGateIndex));
    list.push_back (makeChoice (P::slice, "Slice", divisionNames(), ratchet::defaultDivisionIndex));
    list.push_back (makeFloat (P::sliceMs, "Slice (ms)", skewedRange (1.0f, 500.0f, 50.0f), 50.0f, millisecondsText, parseNumber));
    list.push_back (makeBool (P::sync, "Sync", true));
    list.push_back (makeInt (P::repeats, "Repeats", 1, 64, 4, plainIntText));
    list.push_back (makeFloat (P::curve, "Curve", linearRange (-1.0f, 1.0f), 0.0f, curveText, parseNumber));
    list.push_back (makePercent (P::gateLength, "Gate Length", 5.0f, 100.0f, 100.0f));
    list.push_back (makePercent (P::decay, "Decay", 0.0f, 100.0f, 0.0f));
    list.push_back (makeInt (P::pitchStep, "Pitch Step", -12, 12, 0, signedSemitoneText));
    list.push_back (makePercent (P::scan, "Scan", -100.0f, 100.0f, 0.0f));
    list.push_back (makePercent (P::reverse, "Reverse", 0.0f, 100.0f, 0.0f));
    list.push_back (makeChoice (P::capture, "Capture", toStringArray (captureNames), 0));
    list.push_back (makeFloat (P::smooth, "Smooth", skewedRange (0.5f, 20.0f, 3.0f), 3.0f, millisecondsText, parseNumber));
    list.push_back (makePercent (P::swing, "Swing", 0.0f, 100.0f, 0.0f));
    list.push_back (makeChoice (P::mode, "Mode", toStringArray (modeNames), 0));
    list.push_back (makeChoice (P::snapKey, "Snap Key", toStringArray (snapKeyNames), 0));
    list.push_back (makeChoice (P::snapScale, "Snap Scale", toStringArray (snapScaleNames), 0));

    list.push_back (makeFloat (P::grainSize, "Grain Size", skewedRange (5.0f, 200.0f, 40.0f), 40.0f, millisecondsText, parseNumber));
    list.push_back (makeFloat (P::density, "Density", linearRange (1.0f, 8.0f), 2.0f, densityText, parseNumber));
    list.push_back (makePercent (P::spray, "Spray", 0.0f, 100.0f, 0.0f));
    list.push_back (makeFloat (P::pitchScatter, "Pitch Scatter", linearRange (0.0f, 12.0f), 0.0f, semitoneText, parseNumber));
    list.push_back (makeChoice (P::window, "Window", toStringArray (windowNames), 0));
    list.push_back (makePercent (P::spread, "Spread", 0.0f, 100.0f, 0.0f));

    list.push_back (makeChoice (P::scMode, "SC Mode", toStringArray (scModeNames), 0));
    list.push_back (makeFloat (P::scThreshold, "SC Threshold", linearRange (-60.0f, 0.0f), -24.0f, decibelText, parseNumber));
    list.push_back (makePercent (P::scSens, "SC Sensitivity", 0.0f, 100.0f, 50.0f));
    list.push_back (makeFloat (P::scHoldoff, "SC Holdoff", skewedRange (30.0f, 500.0f, 120.0f), 60.0f, millisecondsText, parseNumber));
    list.push_back (makeFloat (P::scLowCut, "SC Low Cut", logarithmicRange (20.0f, 20000.0f), 20.0f, hertzText, parseHertz));
    list.push_back (makeFloat (P::scHighCut, "SC High Cut", logarithmicRange (20.0f, 20000.0f), 20000.0f, hertzText, parseHertz));
    list.push_back (makeChoice (P::scQuantise, "SC Quantise", toStringArray (quantiseNames), 0));
    list.push_back (makeBool (P::scListen, "Key Listen", false));

    list.push_back (makeChoice (P::midiQuantise, "MIDI Quantise", toStringArray (quantiseNames), 0));

    list.push_back (makeChoice (P::modTarget1, "Mod 1 Target", toStringArray (modTargetNames), 0));
    list.push_back (makePercent (P::modDepth1, "Mod 1 Depth", -100.0f, 100.0f, 0.0f));
    list.push_back (makeChoice (P::modTarget2, "Mod 2 Target", toStringArray (modTargetNames), 0));
    list.push_back (makePercent (P::modDepth2, "Mod 2 Depth", -100.0f, 100.0f, 0.0f));

    list.push_back (makeInt (P::crushBits, "Crush Bits", 2, 16, 16, bitsText));
    list.push_back (makeInt (P::crushRate, "Crush Rate", 1, 64, 1, rateDivisorText));
    list.push_back (makeChoice (P::filterType, "Filter", toStringArray (filterTypeNames), 0));
    list.push_back (makeFloat (P::filterStart, "Filter Start", logarithmicRange (20.0f, 20000.0f), 1000.0f, hertzText, parseHertz));
    list.push_back (makeFloat (P::filterEnd, "Filter End", logarithmicRange (20.0f, 20000.0f), 1000.0f, hertzText, parseHertz));
    list.push_back (makePercent (P::tapeStop, "Tape Stop", 0.0f, 100.0f, 0.0f));
    list.push_back (makePercent (P::scatter, "Scatter", 0.0f, 100.0f, 0.0f));
    list.push_back (makePercent (P::feedback, "Feedback", 0.0f, 90.0f, 0.0f));
    list.push_back (makeInt (P::seed, "Seed", 0, 999, 0, plainIntText));
    list.push_back (makeBool (P::hold, "Hold", false));
    list.push_back (makePercent (P::mix, "Mix", 0.0f, 100.0f, 100.0f));
    list.push_back (makeBool (P::bypass, "Bypass", false));

    jassert (list.size() == numParameters);
    return list;
}

std::size_t slotOfId (const juce::String& id)
{
    for (std::size_t i = 0; i < numParameters; ++i)
        if (id == parameterIds[i])
            return i;

    throw std::logic_error ("Parameter ID '" + id.toStdString() + "' is missing from shell::parameterIds");
}

// ---- Engine mapping helpers --------------------------------------------------

float valueAt (const ParameterValues& values, ParamIndex index) { return values[slot (index)]; }
float unitAt (const ParameterValues& values, ParamIndex index) { return valueAt (values, index) / 100.0f; }
bool switchAt (const ParameterValues& values, ParamIndex index) { return valueAt (values, index) >= 0.5f; }
int integerAt (const ParameterValues& values, ParamIndex index) { return juce::roundToInt (valueAt (values, index)); }

/** A choice index limited to the number of choices, so an array lookup is always in range. */
int choiceAt (const ParameterValues& values, ParamIndex index, std::size_t numChoices)
{
    return juce::jlimit (0, static_cast<int> (numChoices) - 1, integerAt (values, index));
}

template <typename Enum>
Enum enumAt (const ParameterValues& values, ParamIndex index, std::size_t numChoices)
{
    return static_cast<Enum> (choiceAt (values, index, numChoices));
}

double divisionAt (const ParameterValues& values, ParamIndex index)
{
    return ratchet::divisionQuarters (choiceAt (values, index, static_cast<std::size_t> (ratchet::numDivisions)));
}

std::optional<int> snapKeyAt (const ParameterValues& values)
{
    const int choice = choiceAt (values, ParamIndex::snapKey, snapKeyNames.size());
    return choice == 0 ? std::nullopt : std::optional<int> (choice - 1);
}

} // namespace

const char* parameterId (ParamIndex index) { return parameterIds[slot (index)]; }

int straightDivisionIndex (int denominator)
{
    for (int denominatorIndex = 0; denominatorIndex < ratchet::numDivisionDenominators; ++denominatorIndex)
        if ((1 << denominatorIndex) == denominator)
            return denominatorIndex * 3;

    throw std::invalid_argument ("No straight division 1/" + std::to_string (denominator));
}

int gateIndex (double quarters)
{
    for (std::size_t i = 0; i < gateChoiceQuarters.size(); ++i)
        if (juce::exactlyEqual (gateChoiceQuarters[i], quarters))
            return static_cast<int> (i);

    throw std::invalid_argument ("No gate choice of " + std::to_string (quarters) + " quarter notes");
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    ParameterList list = createParameters();
    return { list.begin(), list.end() };
}

ParameterValues defaultParameterValues()
{
    ParameterValues values {};

    for (const auto& parameter : createParameters())
        values[slotOfId (parameter->getParameterID())] = parameter->convertFrom0to1 (parameter->getDefaultValue());

    return values;
}

ParameterValues withParameterValue (const ParameterValues& values, ParamIndex index, float value)
{
    ParameterValues result = values;
    result[slot (index)] = value;
    return result;
}

ratchet::EngineParams toEngineParams (const ParameterValues& values)
{
    using P = ParamIndex;

    return ratchet::EngineParams {
        .gridQuarters = divisionAt (values, P::division),
        .gateQuarters = gateChoiceQuarters[static_cast<std::size_t> (choiceAt (values, P::gate, gateChoiceQuarters.size()))],
        .sliceSync = switchAt (values, P::sync),
        .sliceQuarters = divisionAt (values, P::slice),
        .sliceMs = static_cast<double> (valueAt (values, P::sliceMs)),
        .repeats = integerAt (values, P::repeats),
        .curve = valueAt (values, P::curve),
        .gateLength = unitAt (values, P::gateLength),
        .decay = unitAt (values, P::decay),
        .pitchStep = valueAt (values, P::pitchStep),
        .scan = unitAt (values, P::scan),
        .reverseChance = unitAt (values, P::reverse),
        .capture = enumAt<ratchet::CaptureMode> (values, P::capture, captureNames.size()),
        .smoothMs = valueAt (values, P::smooth),
        .swing = unitAt (values, P::swing),
        .mode = enumAt<ratchet::EngineMode> (values, P::mode, modeNames.size()),
        .snapKey = snapKeyAt (values),
        .snapScale = enumAt<ratchet::SnapScale> (values, P::snapScale, snapScaleNames.size()),

        .grainSizeMs = valueAt (values, P::grainSize),
        .density = valueAt (values, P::density),
        .spray = unitAt (values, P::spray),
        .pitchScatter = valueAt (values, P::pitchScatter),
        .window = enumAt<ratchet::GrainWindow> (values, P::window, windowNames.size()),
        .spread = unitAt (values, P::spread),

        .scMode = enumAt<ratchet::SidechainMode> (values, P::scMode, scModeNames.size()),
        .scThresholdDb = valueAt (values, P::scThreshold),
        .scSensitivity = unitAt (values, P::scSens),
        .scHoldoffMs = valueAt (values, P::scHoldoff),
        .scLowCutHz = valueAt (values, P::scLowCut),
        .scHighCutHz = valueAt (values, P::scHighCut),
        .scQuantise = enumAt<ratchet::QuantiseGrid> (values, P::scQuantise, quantiseNames.size()),
        .scListen = switchAt (values, P::scListen),

        .midiQuantise = enumAt<ratchet::QuantiseGrid> (values, P::midiQuantise, quantiseNames.size()),

        .modTarget1 = enumAt<ratchet::ModTarget> (values, P::modTarget1, modTargetNames.size()),
        .modDepth1 = unitAt (values, P::modDepth1),
        .modTarget2 = enumAt<ratchet::ModTarget> (values, P::modTarget2, modTargetNames.size()),
        .modDepth2 = unitAt (values, P::modDepth2),

        .crushBits = integerAt (values, P::crushBits),
        .crushRateDivisor = integerAt (values, P::crushRate),
        .filterType = enumAt<ratchet::FilterType> (values, P::filterType, filterTypeNames.size()),
        .filterStartHz = valueAt (values, P::filterStart),
        .filterEndHz = valueAt (values, P::filterEnd),
        .tapeStop = unitAt (values, P::tapeStop),
        .scatter = unitAt (values, P::scatter),
        .feedback = unitAt (values, P::feedback),
        .seed = integerAt (values, P::seed),
        .hold = switchAt (values, P::hold),
        .mix = unitAt (values, P::mix),
        .bypass = switchAt (values, P::bypass),
    };
}

} // namespace shell
