#include "PluginState.h"

#include <cmath>
#include <optional>

namespace shell
{

namespace
{

const juce::Identifier rootType { "RatchetState" };
const juce::Identifier parametersType { "Parameters" };
const juce::Identifier patternType { "Pattern" };
const juce::Identifier stepType { "Step" };

const juce::Identifier stateVersionKey { "stateVersion" };
const juce::Identifier presetNameKey { "presetName" };
const juce::Identifier lengthKey { "length" };
const juce::Identifier onKey { "on" };
const juce::Identifier repeatsKey { "repeats" };
const juce::Identifier sliceDivisionKey { "sliceDivision" };
const juce::Identifier pitchKey { "pitch" };
const juce::Identifier reverseKey { "reverse" };
const juce::Identifier chanceKey { "chance" };

constexpr int minRepeats = 1;
constexpr int maxRepeats = 64;
constexpr int maxPitchSemitones = 12;

// ---- Reading single values ---------------------------------------------------

/** A finite number stored under key, or nothing when it is absent or not a number.
    Values read back from XML arrive as strings, values set in code as numbers. */
std::optional<double> readNumber (const juce::ValueTree& tree, const juce::Identifier& key)
{
    if (! tree.hasProperty (key))
        return std::nullopt;

    const juce::var& value = tree.getProperty (key);
    const bool numeric = value.isInt() || value.isInt64() || value.isDouble() || value.isBool();
    const bool numericText = value.isString()
                          && value.toString().trim().isNotEmpty()
                          && value.toString().trim().containsOnly ("0123456789+-.eE");

    if (! numeric && ! numericText)
        return std::nullopt;

    const double number = numeric ? static_cast<double> (value) : value.toString().trim().getDoubleValue();
    return std::isfinite (number) ? std::optional<double> (number) : std::nullopt;
}

std::optional<int> readInteger (const juce::ValueTree& tree, const juce::Identifier& key)
{
    const std::optional<double> number = readNumber (tree, key);

    if (! number.has_value() || std::floor (*number) != *number || std::abs (*number) > 1.0e9)
        return std::nullopt;

    return static_cast<int> (*number);
}

juce::String describe (const juce::ValueTree& tree, const juce::Identifier& key)
{
    return "<" + tree.getType().toString() + "> attribute '" + key.toString() + "' ("
         + (tree.hasProperty (key) ? "value '" + tree.getProperty (key).toString() + "'" : juce::String ("missing")) + ")";
}

// ---- Steps and pattern -------------------------------------------------------

juce::Result validateStep (const ratchet::Step& step, int index)
{
    const juce::String where = "step " + juce::String (index + 1) + ": ";

    if (step.repeats.has_value() && (*step.repeats < minRepeats || *step.repeats > maxRepeats))
        return juce::Result::fail (where + "repeats " + juce::String (*step.repeats) + " is outside 1..64");

    if (step.sliceDivision.has_value() && (*step.sliceDivision < 0 || *step.sliceDivision >= ratchet::numDivisions))
        return juce::Result::fail (where + "slice division " + juce::String (*step.sliceDivision) + " is outside 0.."
                                   + juce::String (ratchet::numDivisions - 1));

    if (std::abs (step.pitchSemitones) > maxPitchSemitones)
        return juce::Result::fail (where + "pitch " + juce::String (step.pitchSemitones) + " is outside -12..+12");

    if (! (step.chance >= 0.0f && step.chance <= 1.0f))
        return juce::Result::fail (where + "chance " + juce::String (step.chance) + " is outside 0..1");

    return juce::Result::ok();
}

juce::ValueTree stepToTree (const ratchet::Step& step)
{
    juce::ValueTree tree { stepType };
    tree.setProperty (onKey, step.on ? 1 : 0, nullptr);
    tree.setProperty (pitchKey, step.pitchSemitones, nullptr);
    tree.setProperty (reverseKey, step.reverse ? 1 : 0, nullptr);
    tree.setProperty (chanceKey, static_cast<double> (step.chance), nullptr);

    if (step.repeats.has_value())
        tree.setProperty (repeatsKey, *step.repeats, nullptr);

    if (step.sliceDivision.has_value())
        tree.setProperty (sliceDivisionKey, *step.sliceDivision, nullptr);

    return tree;
}

/** A 0/1 flag, or nothing when the attribute is anything else. */
std::optional<bool> readFlag (const juce::ValueTree& tree, const juce::Identifier& key)
{
    const std::optional<int> value = readInteger (tree, key);

    if (! value.has_value() || (*value != 0 && *value != 1))
        return std::nullopt;

    return *value == 1;
}

/** An optional integer attribute: absent is an empty optional, present but malformed is an error. */
std::variant<std::optional<int>, StateError> readOptionalInteger (const juce::ValueTree& tree, const juce::Identifier& key)
{
    if (! tree.hasProperty (key))
        return std::optional<int> {};

    const std::optional<int> value = readInteger (tree, key);

    if (! value.has_value())
        return StateError { "Malformed " + describe (tree, key) };

    return value;
}

std::variant<ratchet::Step, StateError> treeToStep (const juce::ValueTree& tree)
{
    const std::optional<bool> on = readFlag (tree, onKey);
    const std::optional<int> pitch = readInteger (tree, pitchKey);
    const std::optional<bool> reverse = readFlag (tree, reverseKey);
    const std::optional<double> chance = readNumber (tree, chanceKey);
    const auto repeats = readOptionalInteger (tree, repeatsKey);
    const auto sliceDivision = readOptionalInteger (tree, sliceDivisionKey);

    if (! on.has_value())
        return StateError { "Malformed " + describe (tree, onKey) };
    if (! pitch.has_value())
        return StateError { "Malformed " + describe (tree, pitchKey) };
    if (! reverse.has_value())
        return StateError { "Malformed " + describe (tree, reverseKey) };
    if (! chance.has_value())
        return StateError { "Malformed " + describe (tree, chanceKey) };
    if (const auto* error = std::get_if<StateError> (&repeats))
        return *error;
    if (const auto* error = std::get_if<StateError> (&sliceDivision))
        return *error;

    return ratchet::Step { .on = *on,
                           .repeats = std::get<std::optional<int>> (repeats),
                           .sliceDivision = std::get<std::optional<int>> (sliceDivision),
                           .pitchSemitones = *pitch,
                           .reverse = *reverse,
                           .chance = static_cast<float> (*chance) };
}

juce::ValueTree patternToTree (const ratchet::Pattern& pattern)
{
    juce::ValueTree tree { patternType };
    tree.setProperty (lengthKey, pattern.length, nullptr);

    for (const ratchet::Step& step : pattern.steps)
        tree.appendChild (stepToTree (step), nullptr);

    return tree;
}

std::variant<ratchet::Pattern, StateError> treeToPattern (const juce::ValueTree& tree)
{
    if (! tree.isValid())
        return StateError { "No <Pattern> element" };

    const std::optional<int> length = readInteger (tree, lengthKey);

    if (! length.has_value())
        return StateError { "Malformed " + describe (tree, lengthKey) };

    if (tree.getNumChildren() != ratchet::maxPatternSteps)
        return StateError { "<Pattern> holds " + juce::String (tree.getNumChildren()) + " steps; expected "
                            + juce::String (ratchet::maxPatternSteps) };

    ratchet::Pattern pattern { .length = *length, .steps = {} };

    for (int i = 0; i < ratchet::maxPatternSteps; ++i)
    {
        const juce::ValueTree child = tree.getChild (i);

        if (! child.hasType (stepType))
            return StateError { "<Pattern> child " + juce::String (i + 1) + " is <" + child.getType().toString() + ">, expected <Step>" };

        const auto step = treeToStep (child);

        if (const auto* error = std::get_if<StateError> (&step))
            return StateError { "Step " + juce::String (i + 1) + ": " + error->reason };

        pattern.steps[static_cast<std::size_t> (i)] = std::get<ratchet::Step> (step);
    }

    if (const juce::Result valid = validatePattern (pattern); valid.failed())
        return StateError { valid.getErrorMessage() };

    return pattern;
}

// ---- Parameters --------------------------------------------------------------

juce::ValueTree valuesToTree (const ParameterValues& values)
{
    juce::ValueTree tree { parametersType };

    for (std::size_t i = 0; i < numParameters; ++i)
        tree.setProperty (parameterId (static_cast<ParamIndex> (i)), static_cast<double> (values[i]), nullptr);

    return tree;
}

std::variant<ParameterValues, StateError> treeToValues (const juce::ValueTree& tree)
{
    if (! tree.isValid())
        return StateError { "No <Parameters> element" };

    ParameterValues values {};

    for (std::size_t i = 0; i < numParameters; ++i)
    {
        const juce::Identifier key { parameterId (static_cast<ParamIndex> (i)) };
        const std::optional<double> value = readNumber (tree, key);

        if (! value.has_value())
            return StateError { "Malformed " + describe (tree, key) };

        values[i] = static_cast<float> (*value);
    }

    return values;
}

// ---- Versions ----------------------------------------------------------------

/** Converts a tree of an older version to the current version, one version step at a time.
    Version 1 is the only version so far, so there is nothing to convert yet; a future
    version N adds the step from N-1 here. Versions with no path to the current one fail. */
std::variant<juce::ValueTree, StateError> migrateToCurrentVersion (const juce::ValueTree& tree, int storedVersion)
{
    if (storedVersion == currentStateVersion)
        return tree;

    return StateError { "Unknown state version " + juce::String (storedVersion) };
}

} // namespace

juce::Result validatePattern (const ratchet::Pattern& pattern)
{
    if (pattern.length < 1 || pattern.length > ratchet::maxPatternSteps)
        return juce::Result::fail ("Pattern length " + juce::String (pattern.length) + " is outside 1.."
                                   + juce::String (ratchet::maxPatternSteps));

    for (std::size_t i = 0; i < pattern.steps.size(); ++i)
        if (const juce::Result valid = validateStep (pattern.steps[i], static_cast<int> (i)); valid.failed())
            return valid;

    return juce::Result::ok();
}

juce::ValueTree stateToTree (const PluginState& state)
{
    juce::ValueTree tree { rootType };
    tree.setProperty (stateVersionKey, currentStateVersion, nullptr);
    tree.setProperty (presetNameKey, state.presetName, nullptr);
    tree.appendChild (valuesToTree (state.values), nullptr);
    tree.appendChild (patternToTree (state.pattern), nullptr);
    return tree;
}

StateReadResult treeToState (const juce::ValueTree& storedTree)
{
    if (! storedTree.hasType (rootType))
        return StateError { "Root element is <" + storedTree.getType().toString() + ">, expected <" + rootType.toString() + ">" };

    const std::optional<int> version = readInteger (storedTree, stateVersionKey);

    if (! version.has_value())
        return StateError { "Malformed " + describe (storedTree, stateVersionKey) };

    if (*version > currentStateVersion)
        return StateError { "State version " + juce::String (*version) + " was written by a newer Ratchet; this build reads up to version "
                            + juce::String (currentStateVersion) + ". Update Ratchet to load it." };

    const auto migrated = migrateToCurrentVersion (storedTree, *version);

    if (const auto* error = std::get_if<StateError> (&migrated))
        return *error;

    const juce::ValueTree& tree = std::get<juce::ValueTree> (migrated);

    const auto values = treeToValues (tree.getChildWithName (parametersType));

    if (const auto* error = std::get_if<StateError> (&values))
        return *error;

    const auto pattern = treeToPattern (tree.getChildWithName (patternType));

    if (const auto* error = std::get_if<StateError> (&pattern))
        return *error;

    return PluginState { .values = std::get<ParameterValues> (values),
                         .pattern = std::get<ratchet::Pattern> (pattern),
                         .presetName = tree.getProperty (presetNameKey).toString() };
}

} // namespace shell
