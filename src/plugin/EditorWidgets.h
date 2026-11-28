#pragma once

#include "LevelTap.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <memory>
#include <vector>

// A row of buttons for one choice parameter. Each click is one host gesture.
class ChoiceSegments final : public juce::Component
{
public:
    ChoiceSegments(juce::RangedAudioParameter& parameter, const juce::StringArray& captions,
                   juce::UndoManager* undoManager = nullptr);

    void setTooltip(const juce::String& text);
    void resized() override;
    std::function<void(int)> onChange;
    int selectedIndex() const noexcept { return selected; }

private:
    void show(float value);

    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    juce::ParameterAttachment attachment;
    int selected = 0;
};

// Vertical peak/RMS meter for one or two channels with a dB scale and readouts.
class LevelMeter final : public juce::Component,
                         public juce::SettableTooltipClient
{
public:
    LevelMeter(juce::String title, juce::Colour colour, bool scaleOnLeft);

    void push(const LevelTap::Reading& reading, float seconds);
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;

private:
    juce::String title;
    juce::Colour colour;
    bool scaleOnLeft = false;
    std::size_t channels = 2;
    std::array<float, LevelTap::maximumChannels> peakDb { -100.0f, -100.0f };
    std::array<float, LevelTap::maximumChannels> rmsDb { -100.0f, -100.0f };
    std::array<float, LevelTap::maximumChannels> heldDb { -100.0f, -100.0f };
};

// Gain the plugin applies to the current hit, centred on unity.
class GainMeter final : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    GainMeter();
    void push(float gainDb, float seconds);
    void paint(juce::Graphics&) override;

private:
    float shownDb = 0.0f;
};
