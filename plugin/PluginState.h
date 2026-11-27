#pragma once

// The one versioned state format, shared by project state, factory presets and user
// preset files:
//
//   <RatchetState stateVersion="1" presetName="Init">
//     <Parameters division="12" gate="3" ... />     one attribute per parameter ID, parameter units
//     <Pattern length="16">
//       <Step on="0" pitch="0" reverse="0" chance="1" [repeats="4"] [sliceDivision="15"]/>  x maxPatternSteps
//     </Pattern>
//   </RatchetState>
//
// An absent repeats or sliceDivision attribute is an empty optional (the step follows the panel).

#include <variant>

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include "Parameters.h"

namespace shell
{

/** The current version written by stateToTree(). */
inline constexpr int currentStateVersion = 1;

/** Everything a project or a preset restores. */
struct PluginState
{
    ParameterValues values;
    ratchet::Pattern pattern;
    juce::String presetName;   // the preset this state came from; empty when none
};

/** Why stored data could not be read. */
struct StateError
{
    juce::String reason;
};

using StateReadResult = std::variant<PluginState, StateError>;

/** Ok when the pattern is within the ranges documented in dsp/Types.h, else the first problem. */
juce::Result validatePattern (const ratchet::Pattern& pattern);

/** Serialises a state in the current version. */
juce::ValueTree stateToTree (const PluginState& state);

/** Reads a tree written by stateToTree() in this or an older version. Never throws; any
    missing, malformed or out-of-range content yields a StateError naming the problem. */
StateReadResult treeToState (const juce::ValueTree& tree);

} // namespace shell
