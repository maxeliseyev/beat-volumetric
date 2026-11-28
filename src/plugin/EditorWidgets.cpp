#include "EditorWidgets.h"

#include "VolumetricLookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace
{

constexpr float floorDb = -100.0f;

float toDb(float gain) noexcept
{
    return gain > 1.0e-5f ? 20.0f * std::log10(gain) : floorDb;
}

juce::String readout(float decibels)
{
    if (decibels <= -99.0f)
        return "-inf";
    return juce::String(decibels, 1);
}

} // namespace

ChoiceSegments::ChoiceSegments(juce::RangedAudioParameter& parameter, const juce::StringArray& captions,
                               juce::UndoManager* undoManager)
    : attachment(parameter, [this](float value) { show(value); }, undoManager)
{
    for (int index = 0; index < captions.size(); ++index)
    {
        auto button = std::make_unique<juce::TextButton>(captions[index]);
        button->setClickingTogglesState(false);
        button->onClick = [this, index]
        {
            attachment.setValueAsCompleteGesture(static_cast<float>(index));
        };
        addAndMakeVisible(*button);
        buttons.push_back(std::move(button));
    }
    attachment.sendInitialUpdate();
}

void ChoiceSegments::setTooltip(const juce::String& text)
{
    for (auto& button : buttons)
        button->setTooltip(text);
}

void ChoiceSegments::show(float value)
{
    selected = std::clamp(juce::roundToInt(value), 0, static_cast<int>(buttons.size()) - 1);
    for (std::size_t index = 0; index < buttons.size(); ++index)
        buttons[index]->setToggleState(static_cast<int>(index) == selected, juce::dontSendNotification);
    if (onChange)
        onChange(selected);
}

void ChoiceSegments::resized()
{
    auto area = getLocalBounds();
    const auto count = static_cast<int>(buttons.size());
    if (count == 0)
        return;
    const auto gap = 4;
    const auto width = (area.getWidth() - gap * (count - 1)) / count;
    for (int index = 0; index < count; ++index)
    {
        auto cell = index == count - 1 ? area : area.removeFromLeft(width);
        buttons[static_cast<std::size_t>(index)]->setBounds(cell);
        area.removeFromLeft(gap);
    }
}

LevelMeter::LevelMeter(juce::String text, juce::Colour accent, bool left)
    : title(std::move(text)), colour(accent), scaleOnLeft(left)
{
    setTooltip("Peak and RMS in dBFS. The top numbers hold the highest peak; click to reset.");
}

void LevelMeter::push(const LevelTap::Reading& reading, float seconds)
{
    if (reading.channels > 0)
        channels = reading.channels;
    const auto fall = 24.0f * seconds;
    const auto rmsCoefficient = 1.0f - std::exp(-seconds / 0.3f);
    for (std::size_t channel = 0; channel < LevelTap::maximumChannels; ++channel)
    {
        const auto source = std::min(channel, channels - 1);
        const auto peak = reading.fresh ? toDb(reading.peak[source]) : floorDb;
        const auto rms = reading.fresh ? toDb(reading.rms[source]) : floorDb;
        peakDb[channel] = std::max(peak, peakDb[channel] - fall);
        rmsDb[channel] += (std::max(rms, floorDb) - rmsDb[channel]) * rmsCoefficient;
        heldDb[channel] = std::max(heldDb[channel], peak);
    }
    repaint();
}

void LevelMeter::mouseDown(const juce::MouseEvent&)
{
    heldDb.fill(floorDb);
    repaint();
}

void LevelMeter::paint(juce::Graphics& graphics)
{
    using namespace volumetric::theme;
    auto area = getLocalBounds();

    graphics.setColour(text);
    graphics.setFont(labelFont(13.0f));
    graphics.drawText(title, area.removeFromTop(20), juce::Justification::centred);

    auto drawRow = [&](const juce::String& name, const std::array<float, 2>& values, juce::Colour valueColour)
    {
        auto row = area.removeFromTop(16);
        graphics.setColour(dim);
        graphics.setFont(labelFont(10.0f));
        auto nameArea = scaleOnLeft ? row.removeFromRight(30) : row.removeFromLeft(30);
        graphics.drawText(name, nameArea, juce::Justification::centred);
        graphics.setFont(readoutFont(11.5f));
        const auto half = row.getWidth() / 2;
        for (std::size_t channel = 0; channel < 2; ++channel)
        {
            auto cell = channel == 0 ? row.removeFromLeft(half) : row;
            const auto value = values[channel];
            graphics.setColour(value > -0.05f ? hot : valueColour);
            graphics.drawText(readout(value), cell, juce::Justification::centred);
        }
    };
    drawRow("PEAK", heldDb, text);
    drawRow("RMS", rmsDb, dim);
    area.removeFromTop(6);

    area.removeFromTop(6);
    area.removeFromBottom(6);
    auto scale = scaleOnLeft ? area.removeFromLeft(30) : area.removeFromRight(30);
    auto bars = area.reduced(4, 0);
    const auto top = static_cast<float>(bars.getY());
    const auto height = static_cast<float>(bars.getHeight());
    auto yFor = [&](float decibels) { return top + (1.0f - meterPosition(decibels)) * height; };

    graphics.setFont(readoutFont(10.0f));
    for (const auto mark : { 0.0f, -1.0f, -3.0f, -6.0f, -12.0f, -24.0f, -40.0f, -60.0f })
    {
        const auto y = yFor(mark);
        graphics.setColour(rule);
        graphics.fillRect(scaleOnLeft ? static_cast<float>(scale.getRight()) - 4.0f : static_cast<float>(scale.getX()),
                          y - 0.5f, 4.0f, 1.0f);
        graphics.setColour(dim);
        const auto labelArea = juce::Rectangle<float>(static_cast<float>(scale.getX()), y - 6.0f,
                                                      static_cast<float>(scale.getWidth()), 12.0f)
                                   .withTrimmedLeft(scaleOnLeft ? 0.0f : 5.0f)
                                   .withTrimmedRight(scaleOnLeft ? 5.0f : 0.0f);
        graphics.drawText(mark == 0.0f ? juce::String("0") : juce::String(juce::roundToInt(mark)), labelArea,
                          scaleOnLeft ? juce::Justification::centredRight : juce::Justification::centredLeft);
    }

    const auto gap = 4;
    const auto barWidth = (bars.getWidth() - gap) / 2;
    for (std::size_t channel = 0; channel < 2; ++channel)
    {
        auto bar = (channel == 0 ? bars.withWidth(barWidth) : bars.withTrimmedLeft(barWidth + gap)).toFloat();
        graphics.setColour(display);
        graphics.fillRect(bar);
        graphics.setColour(colour.withAlpha(0.08f));
        graphics.fillRect(bar);

        const auto peakY = yFor(peakDb[channel]);
        const auto rmsY = yFor(rmsDb[channel]);
        graphics.setColour(colour.withAlpha(0.35f));
        graphics.fillRect(bar.withTop(peakY));
        graphics.setColour(colour);
        graphics.fillRect(bar.withTop(rmsY).reduced(bar.getWidth() * 0.18f, 0.0f));
        if (peakDb[channel] > -6.0f)
        {
            graphics.setColour(hot.withAlpha(0.8f));
            graphics.fillRect(bar.withTop(peakY).withBottom(std::max(peakY, yFor(-6.0f))));
        }

        // Horizontal slats make the column read as a segmented meter.
        graphics.setColour(display.withAlpha(0.55f));
        for (auto y = bar.getBottom() - 3.0f; y > bar.getY(); y -= 3.0f)
            graphics.fillRect(bar.getX(), y, bar.getWidth(), 1.0f);

        if (heldDb[channel] > floorDb)
        {
            graphics.setColour(text.withAlpha(0.8f));
            graphics.fillRect(bar.getX(), yFor(heldDb[channel]) - 1.0f, bar.getWidth(), 1.5f);
        }
    }
}

GainMeter::GainMeter()
{
    setTooltip("Gain on the current hit: above the line lifts a quiet hit, below cuts a loud one.");
}

void GainMeter::push(float gainDb, float seconds)
{
    const auto coefficient = 1.0f - std::exp(-seconds / 0.05f);
    shownDb += (gainDb - shownDb) * coefficient;
    repaint();
}

void GainMeter::paint(juce::Graphics& graphics)
{
    using namespace volumetric::theme;
    auto area = getLocalBounds();
    graphics.setColour(text);
    graphics.setFont(labelFont(11.0f));
    graphics.drawText("HIT GAIN", area.removeFromTop(20), juce::Justification::centred);
    graphics.setFont(readoutFont(11.5f));
    graphics.setColour(std::abs(shownDb) < 0.05f ? dim : amber);
    graphics.drawText((shownDb > 0.05f ? "+" : "") + juce::String(shownDb, 1), area.removeFromTop(16),
                      juce::Justification::centred);
    area.removeFromTop(28);
    area.removeFromBottom(6);

    constexpr float range = 12.0f;
    auto bar = area.withTrimmedLeft(28).withWidth(14).toFloat();
    const auto centre = bar.getCentreY();
    auto yFor = [&](float decibels)
    {
        return centre - std::clamp(decibels, -range, range) / range * bar.getHeight() * 0.5f;
    };

    graphics.setColour(display);
    graphics.fillRect(bar);
    graphics.setColour(amber.withAlpha(0.08f));
    graphics.fillRect(bar);

    const auto y = yFor(shownDb);
    graphics.setColour(amber);
    graphics.fillRect(juce::Rectangle<float>::leftTopRightBottom(bar.getX() + 2.0f, std::min(y, centre),
                                                                bar.getRight() - 2.0f, std::max(y, centre)));
    graphics.setColour(display.withAlpha(0.55f));
    for (auto slat = bar.getBottom() - 3.0f; slat > bar.getY(); slat -= 3.0f)
        graphics.fillRect(bar.getX(), slat, bar.getWidth(), 1.0f);

    graphics.setFont(readoutFont(10.0f));
    for (const auto mark : { 12.0f, 6.0f, 0.0f, -6.0f, -12.0f })
    {
        const auto markY = yFor(mark);
        graphics.setColour(mark == 0.0f ? text : rule);
        graphics.fillRect(bar.getX() - 5.0f, markY - 0.5f, mark == 0.0f ? bar.getWidth() + 10.0f : 4.0f, 1.0f);
        graphics.setColour(dim);
        graphics.drawText((mark > 0.0f ? "+" : "") + juce::String(juce::roundToInt(mark)),
                          juce::Rectangle<float>(static_cast<float>(area.getX()), markY - 6.0f,
                                                 bar.getX() - 7.0f - static_cast<float>(area.getX()), 12.0f),
                          juce::Justification::centredRight);
    }
}
