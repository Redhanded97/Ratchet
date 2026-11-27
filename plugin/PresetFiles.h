#pragma once

// User preset files: one XML file per preset under %APPDATA%\Ratchet\Presets, holding the
// state format of PluginState.h. The file name (without extension) is the preset name.

#include <juce_core/juce_core.h>

#include "PluginState.h"

namespace shell
{

/** %APPDATA%\Ratchet\Presets */
juce::File userPresetDirectory();

/** The file that holds (or would hold) the user preset of this name. */
juce::File userPresetFile (const juce::String& presetName);

/** Names of the preset files in userPresetDirectory(), sorted case-insensitively. */
juce::StringArray listUserPresetNames();

/** Ok when presetName can be used as a file name, else an actionable reason. */
juce::Result validatePresetName (const juce::String& presetName);

/** Writes state to file, replacing any existing file. */
juce::Result writePresetFile (const juce::File& file, const PluginState& state);

/** Reads and validates a preset file. */
StateReadResult readPresetFile (const juce::File& file);

/** Deletes a preset file. */
juce::Result deletePresetFile (const juce::File& file);

} // namespace shell
