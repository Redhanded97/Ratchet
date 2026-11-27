// ratchet_ui_snapshot: renders the editor headless into PNG files for visual review.
// Usage: ratchet_ui_snapshot <output directory>
// Writes one PNG per tab with the Init preset, then more with other factory presets loaded,
// and checks that every parameter is reachable from exactly one control in the editor.
// Exits non-zero on any failure.

#include <cstdio>
#include <memory>
#include <vector>

#include <juce_audio_utils/juce_audio_utils.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{

struct Shot
{
    const char* presetName;
    int tabIndex;
    const char* fileName;
};

// Tab order in the editor: Shape, Grain, Sidechain, Glitch, MIDI.
const std::vector<Shot> shots {
    { "Init", 0, "01-init-shape.png" },
    { "Init", 1, "02-init-grain.png" },
    { "Init", 2, "03-init-sidechain.png" },
    { "Init", 3, "04-init-glitch.png" },
    { "Init", 4, "05-init-midi.png" },
    { "Grain Cloud", 1, "06-grain-cloud-grain.png" },
    { "Kick Chaser", 2, "07-kick-chaser-sidechain.png" },
    { "Broken Shuffle", 3, "08-broken-shuffle-glitch.png" },
    { "Tuned Buzz", 0, "09-tuned-buzz-shape.png" },
    { "Riser", 3, "10-riser-glitch.png" },
};

int countComponentsWithId (juce::Component& root, const juce::String& id)
{
    int count = root.getComponentID() == id ? 1 : 0;

    for (juce::Component* const child : root.getChildren())
        count += countComponentsWithId (*child, id);

    return count;
}

juce::TabbedComponent* findTabs (juce::Component& root)
{
    if (auto* const tabs = dynamic_cast<juce::TabbedComponent*> (&root))
        return tabs;

    for (juce::Component* const child : root.getChildren())
        if (juce::TabbedComponent* const found = findTabs (*child))
            return found;

    return nullptr;
}

/** Controls with the ID in the editor, including tab pages that are not on show (a
    TabbedComponent parents only the current page). */
int countControls (juce::Component& editor, juce::TabbedComponent& tabs, const juce::String& id)
{
    int count = countComponentsWithId (editor, id);

    for (int tab = 0; tab < tabs.getNumTabs(); ++tab)
        if (juce::Component* const page = tabs.getTabContentComponent (tab); page != nullptr && page->getParentComponent() == nullptr)
            count += countComponentsWithId (*page, id);

    return count;
}

/** Number of parameters not reachable from exactly one control; prints each one. */
int checkParameterCoverage (RatchetProcessor& processor, juce::Component& editor, juce::TabbedComponent& tabs)
{
    int failures = 0;

    for (juce::AudioProcessorParameter* const parameter : processor.getParameters())
    {
        const auto* const withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter);

        if (withId == nullptr)
        {
            std::printf ("FAIL  parameter %d has no ID\n", parameter->getParameterIndex());
            ++failures;
            continue;
        }

        const int count = countControls (editor, tabs, withId->paramID);

        if (count != 1)
        {
            std::printf ("FAIL  parameter '%s' has %d controls, expected 1\n", withId->paramID.toRawUTF8(), count);
            ++failures;
        }
    }

    std::printf ("%s  %d parameters checked for exactly one control\n", failures == 0 ? "PASS" : "FAIL",
                 processor.getParameters().size());
    return failures;
}

/** Empty when the PNG was written, else the problem. */
juce::String writeSnapshot (juce::Component& editor, const juce::File& file)
{
    const juce::Image image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f, juce::SoftwareImageType());

    if (! file.deleteFile())
        return "could not replace " + file.getFullPathName();

    juce::FileOutputStream stream (file);

    if (stream.failedToOpen())
        return "could not open " + file.getFullPathName() + ": " + stream.getStatus().getErrorMessage();

    juce::PNGImageFormat png;

    if (! png.writeImageToStream (image, stream))
        return "could not encode " + file.getFullPathName();

    return {};
}

} // namespace

int main (int argc, char* argv[])
{
    const juce::ScopedJuceInitialiser_GUI juceInitialiser;

    if (argc < 2)
    {
        std::fprintf (stderr, "Usage: ratchet_ui_snapshot <output directory>\n");
        return 2;
    }

    const juce::File outputDirectory = juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]);

    if (const juce::Result created = outputDirectory.createDirectory(); created.failed())
    {
        std::fprintf (stderr, "Could not create %s: %s\n", outputDirectory.getFullPathName().toRawUTF8(),
                      created.getErrorMessage().toRawUTF8());
        return 2;
    }

    RatchetProcessor processor;
    const std::unique_ptr<juce::AudioProcessorEditor> editor (createRatchetEditor (processor));
    editor->setVisible (true);

    juce::TabbedComponent* const tabs = findTabs (*editor);

    if (tabs == nullptr)
    {
        std::printf ("FAIL  the editor has no tabs\n");
        return 1;
    }

    int failures = checkParameterCoverage (processor, *editor, *tabs);

    for (const Shot& shot : shots)
    {
        const int presetIndex = processor.getPresetNames().indexOf (shot.presetName);

        if (presetIndex < 0)
        {
            std::printf ("FAIL  %s - no factory preset called '%s'\n", shot.fileName, shot.presetName);
            ++failures;
            continue;
        }

        if (presetIndex != processor.getCurrentPresetIndex())
            processor.loadPreset (presetIndex);

        processor.dispatchPendingMessages();   // delivers the change message to the editor now
        tabs->setCurrentTabIndex (shot.tabIndex);

        const juce::File file = outputDirectory.getChildFile (shot.fileName);
        const juce::String problem = writeSnapshot (*editor, file);
        std::printf ("%s  %s%s\n", problem.isEmpty() ? "PASS" : "FAIL", file.getFullPathName().toRawUTF8(),
                     problem.isEmpty() ? "" : (" - " + problem).toRawUTF8());
        failures += problem.isEmpty() ? 0 : 1;
    }

    std::printf ("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
