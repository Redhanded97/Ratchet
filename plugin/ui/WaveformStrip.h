#pragma once

// The scrolling waveform strip: the last few seconds of display frames, input peaks in a
// neutral colour, wet peaks in the accent colour and the active slice highlighted.

#include <array>
#include <span>

#include <juce_audio_utils/juce_audio_utils.h>

#include "dsp/Types.h"

namespace ui
{

inline constexpr double waveformSeconds = 4.0;
inline constexpr int waveformFrameCount = static_cast<int> (waveformSeconds * ratchet::displayFrameRateHz);

/** A fixed-size ring of the newest display frames. */
struct FrameHistory
{
    std::array<ratchet::DisplayFrame, static_cast<std::size_t> (waveformFrameCount)> frames;
    int nextWrite;   // ring position the next frame goes to
    int count;       // frames held, up to waveformFrameCount
};

/** An empty history. */
FrameHistory emptyFrameHistory();

/** history with frames appended; the oldest frames drop out once the ring is full. */
FrameHistory appendFrames (const FrameHistory& history, std::span<const ratchet::DisplayFrame> frames);

/** The frame age frames before the newest one (age 0 is the newest). age must be below count. */
const ratchet::DisplayFrame& frameAtAge (const FrameHistory& history, int age);

class WaveformStrip final : public juce::Component,
                            public juce::SettableTooltipClient
{
public:
    WaveformStrip();

    void setHistory (const FrameHistory& newHistory);

    void paint (juce::Graphics& g) override;

private:
    FrameHistory history;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveformStrip)
};

} // namespace ui
