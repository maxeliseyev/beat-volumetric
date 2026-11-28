#include "ScopeView.h"

#include "VolumetricLookAndFeel.h"

#include <algorithm>
#include <cmath>

void ScopeView::setFrame(const HitScope::Frame& next)
{
    frame = next;
    hasFrame = next.hasSignal;
    repaint();
}

void ScopeView::paint(juce::Graphics& graphics)
{
    using namespace volumetric::theme;
    const auto panel = getLocalBounds().toFloat();
    graphics.setColour(display);
    graphics.fillRect(panel);
    graphics.setColour(rule);
    graphics.drawRect(panel, 1.0f);

    auto area = getLocalBounds().reduced(12, 8);
    auto caption = area.removeFromBottom(16);
    const auto gap = 10;
    auto inputLane = area.removeFromTop((area.getHeight() - gap) / 2);
    area.removeFromTop(gap);
    auto outputLane = area;

    const auto inputColour = accent.withAlpha(0.7f);
    const auto outputColour = amber;

    auto drawLane = [&](juce::Rectangle<int> lane, const HitScope::Column* columns, juce::Colour colour,
                        const char* title)
    {
        const auto top = static_cast<float>(lane.getY());
        const auto bottom = static_cast<float>(lane.getBottom());
        const auto mid = (top + bottom) * 0.5f;
        const auto half = (bottom - top) * 0.5f;
        auto yFor = [&](float sample) { return mid - std::clamp(sample, -1.0f, 1.0f) * half; };

        for (int division = 1; division < 8; ++division)
        {
            const auto x = lane.getX() + lane.getWidth() * division / 8;
            graphics.setColour(division == 4 ? rule : faint);
            graphics.drawVerticalLine(x, top, bottom);
        }
        for (const auto mark : { 0.5f, 0.0f, -0.5f })
        {
            graphics.setColour(mark == 0.0f ? rule : faint);
            graphics.drawHorizontalLine(juce::roundToInt(yFor(mark)), static_cast<float>(lane.getX()),
                                        static_cast<float>(lane.getRight()));
        }

        if (hasFrame)
        {
            graphics.setColour(colour);
            const auto width = static_cast<float>(lane.getWidth()) / static_cast<float>(HitScope::columns);
            for (std::size_t index = 0; index < HitScope::columns; ++index)
            {
                const auto& column = columns[index];
                if (!column.touched)
                    continue;
                const auto x = static_cast<float>(lane.getX()) + static_cast<float>(index) * width;
                const auto y0 = yFor(column.maximum);
                const auto y1 = yFor(column.minimum);
                graphics.fillRect(x, y0, std::max(1.0f, width), std::max(1.0f, y1 - y0));
            }
            if (frame.writeColumn >= 0)
            {
                const auto x = lane.getX() + lane.getWidth() * frame.writeColumn / static_cast<int>(HitScope::columns);
                graphics.setColour(text.withAlpha(0.35f));
                graphics.drawVerticalLine(x, top, bottom);
            }
        }

        if (title[0] == '\0')
            return;
        auto tag = juce::Rectangle<int>(lane.getX(), lane.getY(), 40, 16);
        graphics.setColour(display.withAlpha(0.85f));
        graphics.fillRect(tag);
        graphics.setColour(colour);
        graphics.setFont(labelFont(11.0f));
        graphics.drawText(title, tag.withTrimmedLeft(2), juce::Justification::centredLeft);
    };

    // Stereo splits each lane into left over right; mono keeps one line per lane.
    auto drawGroup = [&](juce::Rectangle<int> lane, const std::array<std::array<HitScope::Column, HitScope::columns>, 2>& channels,
                         juce::Colour colour, const char* title)
    {
        if (!frame.stereo)
        {
            drawLane(lane, channels[0].data(), colour, title);
            return;
        }
        auto upper = lane.removeFromTop((lane.getHeight() - 4) / 2);
        lane.removeFromTop(4);
        drawLane(upper, channels[0].data(), colour, title);
        drawLane(lane, channels[1].data(), colour, "");
        graphics.setFont(labelFont(10.0f));
        graphics.setColour(colour.withAlpha(0.8f));
        graphics.drawText("L", upper.withTrimmedLeft(upper.getWidth() - 40).removeFromTop(14), juce::Justification::centredLeft);
        graphics.drawText("R", lane.withTrimmedLeft(lane.getWidth() - 40).removeFromTop(14), juce::Justification::centredLeft);
    };
    drawGroup(inputLane, frame.input, inputColour, "IN");
    drawGroup(outputLane, frame.output, outputColour, "OUT");
    drawGain(graphics, inputLane.getUnion(outputLane));

    if (!hasFrame)
    {
        graphics.setColour(dim);
        graphics.setFont(labelFont(12.0f));
        graphics.drawFittedText("PLAY TO FILL THE LAST 2 BARS", getLocalBounds().reduced(20), juce::Justification::centred, 1);
    }

    graphics.setFont(labelFont(10.0f));
    graphics.setColour(dim);
    const auto span = frame.musical ? juce::String(HitScope::bars) + " BARS" : juce::String(frame.spanSeconds, 1) + " S";
    graphics.drawText(span, caption, juce::Justification::centredLeft);
    graphics.drawText(juce::String::fromUTF8("LINE: GAIN ON EACH HIT, ±12 dB  ·  OUT IS AFTER LEVELING"), caption,
                      juce::Justification::centredRight);
}

void ScopeView::drawGain(juce::Graphics& graphics, juce::Rectangle<int> area) const
{
    using namespace volumetric::theme;
    // Unity runs through the middle, between the lanes: cuts dip towards OUT,
    // lifts rise towards IN, so each hit's correction sits next to its peak.
    constexpr float range = 12.0f;
    const auto zero = static_cast<float>(area.getCentreY());
    const auto half = static_cast<float>(area.getHeight()) * 0.5f;
    auto yFor = [&](float decibels) { return zero - std::clamp(decibels, -range, range) / range * half; };

    graphics.setFont(readoutFont(9.5f));
    for (const auto mark : { 6.0f, 0.0f, -6.0f, -12.0f })
    {
        const auto y = yFor(mark);
        graphics.setColour(amber.withAlpha(mark == 0.0f ? 0.35f : 0.12f));
        graphics.drawHorizontalLine(juce::roundToInt(y), static_cast<float>(area.getX()),
                                    static_cast<float>(area.getRight()) - 26.0f);
        graphics.setColour(amber.withAlpha(0.55f));
        graphics.drawText((mark > 0.0f ? "+" : "") + juce::String(juce::roundToInt(mark)),
                          juce::Rectangle<float>(static_cast<float>(area.getRight()) - 24.0f, y - 6.0f, 24.0f, 12.0f),
                          juce::Justification::centredRight);
    }
    if (!hasFrame)
        return;

    const auto width = static_cast<float>(area.getWidth() - 26) / static_cast<float>(HitScope::columns);
    juce::Path line;
    juce::Path fill;
    bool open = false;
    float lastX = 0.0f;
    auto close = [&]
    {
        if (!open)
            return;
        fill.lineTo(lastX, zero);
        fill.closeSubPath();
        open = false;
    };
    for (std::size_t index = 0; index < HitScope::columns; ++index)
    {
        const auto& column = frame.gain[index];
        // The column after the write head still holds the previous pass: break there.
        const auto breakHere = frame.writeColumn >= 0 && static_cast<int>(index) == frame.writeColumn + 1;
        if (!column.touched || breakHere)
        {
            close();
            if (!column.touched)
                continue;
        }
        const auto value = std::abs(column.lowestDb) >= std::abs(column.highestDb) ? column.lowestDb : column.highestDb;
        const auto x = static_cast<float>(area.getX()) + (static_cast<float>(index) + 0.5f) * width;
        const auto y = yFor(value);
        if (!open)
        {
            line.startNewSubPath(x, y);
            fill.startNewSubPath(x, zero);
            fill.lineTo(x, y);
            open = true;
        }
        else
        {
            line.lineTo(x, y);
            fill.lineTo(x, y);
        }
        lastX = x;
    }
    close();

    graphics.setColour(amber.withAlpha(0.16f));
    graphics.fillPath(fill);
    graphics.setColour(amber);
    graphics.strokePath(line, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}
