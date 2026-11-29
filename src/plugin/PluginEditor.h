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
    void paintStatus(juce::Graphics&);
    void showManualTarget(bool manual);
    void showCustomTiming(bool custom);
    void setAdvancedOpen(bool open);
    std::unique_ptr<ChoiceSegments> segments(const juce::String& id, const juce::StringArray& captions);

    BeatVolumetricAudioProcessor& volumetricProcessor;
    VolumetricLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltips { this, 600 };

    juce::Slider amount, length, lowCut, targetLevel, autoLevel, hold, release, followHold, followRelease, mix, inputTrim, outputTrim;
    std::unique_ptr<ChoiceSegments> targetMode, timingMode, releaseCurve, levelingMode, channelMode, monoChannel;
    juce::TextButton advancedButton, peakButton;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> peakAttachment;
    LevelMeter inputMeter { "INPUT", volumetric::theme::accent, false };
    LevelMeter outputMeter { "OUTPUT", volumetric::theme::amber, true };
    GainMeter gainMeter;
    ScopeView scope;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> strengthAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> lengthAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> lowCutAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> targetAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> holdAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> releaseAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> mixAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> inputTrimAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outputTrimAttachment;

    std::vector<Caption> captions;
    juce::Rectangle<int> headerArea, sectionArea, statusArea, levelCaptionArea, levelLegendArea, advancedRuleArea;
    juce::String statusText, hitsText, peakText, spreadText;
    bool manualTarget = false;
    bool customTiming = false;
    bool advancedOpen = false;
};
