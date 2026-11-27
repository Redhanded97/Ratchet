#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

class RatchetProcessor;

/** Creates the plug-in editor. Called by RatchetProcessor::createEditor(); the host owns the result. */
juce::AudioProcessorEditor* createRatchetEditor (RatchetProcessor& processor);
