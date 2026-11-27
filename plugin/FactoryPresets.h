#pragma once

// The factory bank: the 16 presets of the design spec's "Factory presets" table, embedded
// in the binary and read-only. Each is a set of overrides on the parameter defaults plus
// a step pattern; "Init" is the defaults with a 16-step pattern whose 13th step is on.

#include <array>
#include <vector>

#include "PluginState.h"

namespace shell
{

/** The factory presets in bank order (Init first). Always ratchet::numPresetSlots entries. */
std::vector<PluginState> makeFactoryPresets (const ParameterValues& defaults);

/** The engine-unit bank fired by MIDI notes 48..63, converted with toEngineParams(). */
std::array<ratchet::EngineParams, ratchet::numPresetSlots> makePresetBank (const std::vector<PluginState>& factoryPresets);

} // namespace shell
