#include "WaveformStrip.h"

#include "Theme.h"

namespace ui
{

FrameHistory emptyFrameHistory() { return FrameHistory { {}, 0, 0 }; }

FrameHistory appendFrames (const FrameHistory& history, std::span<const ratchet::DisplayFrame> frames)
{
    FrameHistory result = history;

    for (const ratchet::DisplayFrame& frame : frames)
    {
        result.frames[static_cast<std::size_t> (result.nextWrite)] = frame;
        result.nextWrite = (result.nextWrite + 1) % waveformFrameCount;
        result.count = juce::jmin (result.count + 1, waveformFrameCount);
    }

    return result;
}

const ratchet::DisplayFrame& frameAtAge (const FrameHistory& history, int age)
{
    jassert (age >= 0 && age < history.count);
    const int index = (history.nextWrite - 1 - age + 2 * waveformFrameCount) % waveformFrameCount;
    return history.frames[static_cast<std::size_t> (index)];
}

namespace
{

constexpr float labelHeight = 12.0f;

void drawPeaks (juce::Graphics& g, const FrameHistory& history, juce::Rectangle<float> area)
{
    const float columnWidth = area.getWidth() / static_cast<float> (waveformFrameCount);
    const float centreY = area.getCentreY();
    const float halfHeight = area.getHeight() * 0.5f;
    const float lineWidth = juce::jmax (1.0f, columnWidth * 0.8f);

    for (int age = 0; age < history.count; ++age)
    {
        const ratchet::DisplayFrame& frame = frameAtAge (history, age);
        const float x = area.getRight() - (static_cast<float> (age) + 0.5f) * columnWidth;
        const float input = juce::jlimit (0.0f, 1.0f, frame.inputPeak) * halfHeight;
        const float wet = juce::jlimit (0.0f, 1.0f, frame.wetPeak) * halfHeight;

        g.setColour (theme::neutralWave);
        g.drawLine (x, centreY - input, x, centreY + input, lineWidth);

        if (wet > 0.0f)
        {
            g.setColour (theme::accent);
            g.drawLine (x, centreY - wet, x, centreY + wet, lineWidth);
        }
    }
}

/** Highlights the slice the newest frame is playing, when an event is active. */
void drawActiveSlice (juce::Graphics& g, const FrameHistory& history, juce::Rectangle<float> area)
{
    if (history.count == 0)
        return;

    const ratchet::DisplayFrame& newest = frameAtAge (history, 0);

    if (! newest.eventActive || newest.sliceLengthSeconds <= 0.0f)
        return;

    const float pixelsPerSecond = area.getWidth() / static_cast<float> (waveformSeconds);
    const float startX = area.getRight() - newest.sliceStartSecondsAgo * pixelsPerSecond;
    const float endX = startX + newest.sliceLengthSeconds * pixelsPerSecond;
    const juce::Rectangle<float> slice = juce::Rectangle<float>::leftTopRightBottom (
        juce::jmax (area.getX(), startX), area.getY(), juce::jmin (area.getRight(), endX), area.getBottom());

    if (slice.getWidth() <= 0.0f)
        return;

    g.setColour (theme::accent.withAlpha (0.16f));
    g.fillRect (slice);
    g.setColour (theme::accent.withAlpha (0.8f));
    g.drawVerticalLine (juce::roundToInt (slice.getX()), slice.getY(), slice.getBottom());
    g.drawVerticalLine (juce::roundToInt (slice.getRight()) - 1, slice.getY(), slice.getBottom());
}

} // namespace

WaveformStrip::WaveformStrip()
    : history (emptyFrameHistory())
{
    setOpaque (true);
    setTooltip ("The last 4 seconds: input in grey, the ratchet output in orange. "
                "The shaded band is the slice being repeated right now.");
}

void WaveformStrip::setHistory (const FrameHistory& newHistory)
{
    history = newHistory;
    repaint();
}

void WaveformStrip::paint (juce::Graphics& g)
{
    const juce::Rectangle<float> bounds = getLocalBounds().toFloat();
    g.setColour (theme::background);
    g.fillRect (bounds);
    g.setColour (theme::outline);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 4.0f, 1.0f);

    juce::Rectangle<float> area = bounds.reduced (8.0f, 6.0f);
    const juce::Rectangle<float> labels = area.removeFromBottom (labelHeight + 2.0f);

    // One faint line per second, so the time scale reads at a glance.
    g.setColour (theme::widget);

    for (int second = 1; second < static_cast<int> (waveformSeconds); ++second)
        g.drawVerticalLine (juce::roundToInt (area.getRight() - area.getWidth() * static_cast<float> (second) / static_cast<float> (waveformSeconds)),
                            area.getY(), area.getBottom());

    g.drawHorizontalLine (juce::roundToInt (area.getCentreY()), area.getX(), area.getRight());

    drawActiveSlice (g, history, area);
    drawPeaks (g, history, area);

    g.setFont (theme::plainFont (labelHeight));
    g.setColour (theme::mutedText);
    g.drawText ("4 s ago", labels, juce::Justification::bottomLeft, false);
    g.drawText ("now", labels, juce::Justification::bottomRight, false);

    if (history.count == 0)
        g.drawText ("Waiting for audio. Press play in the host to see the last 4 seconds here.",
                    labels, juce::Justification::centredBottom, false);
}

} // namespace ui
