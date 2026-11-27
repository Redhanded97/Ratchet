#include "PresetFiles.h"

namespace shell
{

namespace
{

constexpr const char* presetExtension = ".ratchetpreset";

} // namespace

juce::File userPresetDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Ratchet")
        .getChildFile ("Presets");
}

juce::File userPresetFile (const juce::String& presetName)
{
    return userPresetDirectory().getChildFile (presetName + presetExtension);
}

juce::StringArray listUserPresetNames()
{
    juce::StringArray names;

    for (const juce::File& file : userPresetDirectory().findChildFiles (juce::File::findFiles, false,
                                                                        juce::String ("*") + presetExtension,
                                                                        juce::File::FollowSymlinks::no))
        names.add (file.getFileNameWithoutExtension());

    names.sortNatural();
    return names;
}

juce::Result validatePresetName (const juce::String& presetName)
{
    if (presetName.trim().isEmpty())
        return juce::Result::fail ("The preset name is empty. Type a name for the preset.");

    if (presetName != presetName.trim() || juce::File::createLegalFileName (presetName) != presetName)
        return juce::Result::fail ("The preset name '" + presetName + "' cannot be used as a file name. "
                                   "Remove leading or trailing spaces and the characters \\ / : * ? \" < > |");

    return juce::Result::ok();
}

juce::Result writePresetFile (const juce::File& file, const PluginState& state)
{
    if (const juce::Result created = file.getParentDirectory().createDirectory(); created.failed())
        return juce::Result::fail ("Could not create the preset folder " + file.getParentDirectory().getFullPathName()
                                   + ": " + created.getErrorMessage());

    const std::unique_ptr<juce::XmlElement> xml = stateToTree (state).createXml();

    if (xml == nullptr || ! xml->writeTo (file))
        return juce::Result::fail ("Could not write the preset file " + file.getFullPathName()
                                   + ". Check that the folder exists and is writable.");

    return juce::Result::ok();
}

StateReadResult readPresetFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return StateError { "The preset file " + file.getFullPathName() + " does not exist" };

    juce::XmlDocument document { file };
    const std::unique_ptr<juce::XmlElement> xml = document.getDocumentElement();

    if (xml == nullptr)
        return StateError { "The preset file " + file.getFullPathName() + " is not valid XML: " + document.getLastParseError() };

    const StateReadResult state = treeToState (juce::ValueTree::fromXml (*xml));

    if (const auto* error = std::get_if<StateError> (&state))
        return StateError { "The preset file " + file.getFullPathName() + " is not a Ratchet preset: " + error->reason };

    return state;
}

juce::Result deletePresetFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return juce::Result::fail ("The preset file " + file.getFullPathName() + " does not exist");

    if (! file.deleteFile())
        return juce::Result::fail ("Could not delete the preset file " + file.getFullPathName()
                                   + ". Check that it is not read-only or open in another program.");

    return juce::Result::ok();
}

} // namespace shell
