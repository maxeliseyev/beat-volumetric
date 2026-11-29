#pragma once

#include "dsp/GainStage.h"
#include "dsp/LengthMacro.h"
#include "dsp/StreamingLeveler.h"
#include "HitScope.h"
#include "HitTelemetry.h"
#include "LevelTap.h"
#if BEAT_LEVELER_RUST
#include "RustTelemetry.h"
#include "rust/RustDsp.h"
#endif

#include <array>
#include <atomic>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>

class BeatVolumetricAudioProcessor final : public juce::AudioProcessor
{
public:
    BeatVolumetricAudioProcessor();

    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    juce::AudioProcessorValueTreeState& state() noexcept { return parameters; }
    std::uint64_t detectedHits() const noexcept { return hitCount.load(); }
    float lastPeakDbfs() const noexcept { return lastPeak.load(); }
    float lastGainDb() const noexcept { return gain.load(); }
    float lastConfidence() const noexcept { return confidence.load(); }
    // Hold and Release in use: from Length, or the Custom values.
    float effectiveHoldMs() const noexcept;
    float effectiveReleaseMs() const noexcept;
    std::size_t copyHits(HitTelemetrySample* destination, std::size_t count) const noexcept
    {
        return hitTelemetry.copy(destination, count);
    }
    // Editor thread only.
    bool copyScope(HitScope::Frame& destination) noexcept
    {
        return hitScope.copyFrame(destination);
    }
    std::int64_t lastOnsetSample() const noexcept { return onsetSample.load(); }
    // Mono channel: 0 Left, 1 Right, 2 L+R.
    int monoChannel() const noexcept
    {
        return monoChannelParameter != nullptr ? juce::roundToInt(monoChannelParameter->load(std::memory_order_relaxed)) : 2;
    }
    bool monoMode() const noexcept
    {
        return channelModeParameter != nullptr && channelModeParameter->load(std::memory_order_relaxed) > 0.5f;
    }
    LevelTap::Reading takeInputLevels() noexcept { return inputLevels.take(); }
    LevelTap::Reading takeOutputLevels() noexcept { return outputLevels.take(); }

private:
    // The DSP and the audio-thread telemetry: Rust with BEAT_LEVELER_RUST,
    // C++ otherwise (docs/plan.md, "Перенос ядра на Rust").
#if BEAT_LEVELER_RUST
    using Leveler = beat::leveler::rust::StreamingLeveler;
    using Gain = beat::leveler::rust::GainStage;
    using Length = beat::leveler::rust::LengthMacro;
    using Levels = beat::leveler::rust::LevelTap;
    using Hits = beat::leveler::rust::HitTelemetry;
    using Scope = beat::leveler::rust::HitScope;
#else
    using Leveler = beat::leveler::StreamingLeveler;
    using Gain = beat::leveler::GainStage;
    using Length = beat::leveler::LengthMacro;
    using Levels = LevelTap;
    using Hits = HitTelemetry;
    using Scope = HitScope;
#endif

    static BusesProperties buses();
    static juce::AudioProcessorValueTreeState::ParameterLayout parameterLayout();

    juce::AudioProcessorValueTreeState parameters;
    Leveler leveler;
    Gain inputGain;
    Gain outputGain;
    std::array<beat::leveler::OnsetEvent, 32> events {};
    std::array<beat::leveler::HitMeasurement, 32> measurements {};
    std::atomic<std::uint64_t> hitCount { 0 };
    std::atomic<float> lastPeak { -240.0f };
    std::atomic<float> gain { 0.0f };
    std::atomic<float> confidence { 0.0f };
    std::atomic<std::int64_t> onsetSample { -1 };
    Hits hitTelemetry;
    Scope hitScope;
    std::vector<float> appliedGain;
    bool gainShown = false;
    Levels inputLevels;
    Levels outputLevels;
    std::int64_t inputCounter = 0;
    std::atomic<float>* strengthParameter = nullptr;
    std::atomic<float>* targetModeParameter = nullptr;
    std::atomic<float>* targetDbfsParameter = nullptr;
    std::atomic<float>* holdParameter = nullptr;
    std::atomic<float>* releaseParameter = nullptr;
    std::atomic<float>* releaseCurveParameter = nullptr;
    std::atomic<float>* modeParameter = nullptr;
    std::atomic<float>* channelModeParameter = nullptr;
    std::atomic<float>* peakParameter = nullptr;
    std::atomic<float>* monoChannelParameter = nullptr;
    std::atomic<float>* mixParameter = nullptr;
    std::atomic<float>* lengthParameter = nullptr;
    std::atomic<float>* lowCutParameter = nullptr;
    std::atomic<float>* timingParameter = nullptr;
    std::atomic<float>* inputGainParameter = nullptr;
    std::atomic<float>* outputGainParameter = nullptr;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BeatVolumetricAudioProcessor)
};
