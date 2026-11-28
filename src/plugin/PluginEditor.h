#pragma once

#include "EditorWidgets.h"
#include "PluginProcessor.h"
#include "ScopeView.h"
#include "VolumetricLookAndFeel.h"

#include <memory>
#include <vector>

class BeatVolumetricAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                  private juce::Timer
{
public:
    explicit BeatVolumetricAudioProcessorEditor(BeatVolumetricAudioProcessor&);
    ~BeatVolumetricAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    struct Caption
    {
        juce::Rectangle<int> area;
        juce::String text;
        juce::Justification justification = juce::Justification::centred;
        bool small = false;
    };

    void timerCallback() override;
    void showManualTarget(bool manual);
    std::unique_ptr<ChoiceSegments> segments(const juce::String& id, const juce::StringArray& captions);

    BeatVolumetricAudioProcessor& volumetricProcessor;
    VolumetricLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltips { this, 600 };

    juce::Slider strength, targetLevel, autoLevel, hold, release, mix, inputTrim, outputTrim;
    std::unique_ptr<ChoiceSegments> targetMode, releaseCurve, levelingMode, detectSource;
    LevelMeter inputMeter { "INPUT", volumetric::theme::accent, false };
    LevelMeter outputMeter { "OUTPUT", volumetric::theme::amber, true };
    GainMeter gainMeter;
    ScopeView scope;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> strengthAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> targetAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> holdAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> releaseAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> mixAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> inputTrimAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outputTrimAttachment;

    std::vector<Caption> captions;
    juce::Rectangle<int> headerArea, sectionArea, statusArea, levelCaptionArea, levelLegendArea;
    juce::String statusText, hitsText, peakText, spreadText;
    bool manualTarget = false;
};
