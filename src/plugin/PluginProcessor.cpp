#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "StateMigration.h"

#include <cmath>
#include <cstddef>

namespace
{
float db(float value)
{
    return 20.0f * std::log10(juce::jmax(value, 1.0e-12f));
}
}

BeatVolumetricAudioProcessor::BeatVolumetricAudioProcessor()
    : AudioProcessor(buses()), parameters(*this, nullptr, "BeatVolumetric", parameterLayout())
{
    strengthParameter = parameters.getRawParameterValue("strength");
    targetModeParameter = parameters.getRawParameterValue("target_mode");
    targetDbfsParameter = parameters.getRawParameterValue("target_dbfs");
    holdParameter = parameters.getRawParameterValue("hold_ms");
    releaseParameter = parameters.getRawParameterValue("release_ms");
    releaseCurveParameter = parameters.getRawParameterValue("release_curve");
    modeParameter = parameters.getRawParameterValue("mode");
    channelModeParameter = parameters.getRawParameterValue("channel_mode");
    peakParameter = parameters.getRawParameterValue("detect_peak");
    monoChannelParameter = parameters.getRawParameterValue("mono_channel");
    mixParameter = parameters.getRawParameterValue("mix");
    lengthParameter = parameters.getRawParameterValue("length");
    lowCutParameter = parameters.getRawParameterValue("detect_low_cut_hz");
    timingParameter = parameters.getRawParameterValue("timing");
    inputGainParameter = parameters.getRawParameterValue("input_gain_db");
    outputGainParameter = parameters.getRawParameterValue("output_gain_db");
}

juce::AudioProcessor::BusesProperties BeatVolumetricAudioProcessor::buses()
{
    return BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true)
                           .withOutput("Output", juce::AudioChannelSet::stereo(), true);
}

juce::AudioProcessorValueTreeState::ParameterLayout BeatVolumetricAudioProcessor::parameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> result;
    const auto percent = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction([](float value, int)
        {
            return juce::String(juce::roundToInt(value * 100.0f)) + " %";
        })
        .withValueFromStringFunction([](const juce::String& text)
        {
            return juce::jlimit(0.0f, 1.0f, text.getFloatValue() / 100.0f);
        });
    result.push_back(std::make_unique<juce::AudioParameterFloat>("strength", "Amount",
        juce::NormalisableRange<float>(0.0f, 1.0f), 0.5f, percent));
    result.push_back(std::make_unique<juce::AudioParameterChoice>("target_mode", "Target",
        juce::StringArray { "Auto", "Manual" }, 0));
    result.push_back(std::make_unique<juce::AudioParameterFloat>("target_dbfs", "Target level",
        juce::NormalisableRange<float>(-36.0f, -3.0f, 0.1f), -12.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([](float value, int) { return juce::String(value, 1) + " dB"; })
            .withValueFromStringFunction([](const juce::String& text)
            {
                return juce::jlimit(-36.0f, -3.0f, text.getFloatValue());
            })));
    const auto milliseconds = [](float low, float high, float initial, const juce::String& id,
                                 const juce::String& name)
    {
        return std::make_unique<juce::AudioParameterFloat>(id, name,
            juce::NormalisableRange<float>(low, high, 1.0f), initial,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction([](float value, int) { return juce::String(juce::roundToInt(value)) + " ms"; })
                .withValueFromStringFunction([low, high](const juce::String& text)
                {
                    return juce::jlimit(low, high, text.getFloatValue());
                }));
    };
    // "window_ms" is retired: its ID is not reused. Hold and Release replace it.
    result.push_back(milliseconds(20.0f, 400.0f, 120.0f, "hold_ms", "Hold"));
    result.push_back(milliseconds(1.0f, 200.0f, 60.0f, "release_ms", "Release"));
    result.push_back(std::make_unique<juce::AudioParameterChoice>("release_curve", "Release curve",
        juce::StringArray { "Linear", "Curved" }, 1));
    result.push_back(std::make_unique<juce::AudioParameterChoice>("mode", "Mode",
        juce::StringArray { "Both", "Cut loud", "Lift quiet" }, 0));
    // "detect_source" is retired (not reused): Stereo/Mono and Peak replace it.
    result.push_back(std::make_unique<juce::AudioParameterChoice>("channel_mode", "Channels",
        juce::StringArray { "Stereo", "Mono" }, 0));
    result.push_back(std::make_unique<juce::AudioParameterBool>("detect_peak", "Peak detect", false));
    // Which channel of a stereo input Mono listens to. The gain still goes on both.
    result.push_back(std::make_unique<juce::AudioParameterChoice>("mono_channel", "Mono channel",
        juce::StringArray { "Left", "Right", "L+R" }, 2));
    result.push_back(std::make_unique<juce::AudioParameterFloat>("mix", "Dry/Wet",
        juce::NormalisableRange<float>(0.0f, 1.0f), 1.0f, percent));
    // Trims around the leveler: Input sets what the detector and meter see,
    // Output matches the leveled result back to the session.
    const auto trim = [](const juce::String& id, const juce::String& name)
    {
        return std::make_unique<juce::AudioParameterFloat>(id, name,
            juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction([](float value, int)
                {
                    return (value > 0.05f ? "+" : "") + juce::String(value, 1) + " dB";
                })
                .withValueFromStringFunction([](const juce::String& text)
                {
                    return juce::jlimit(-24.0f, 24.0f, text.getFloatValue());
                }));
    };
    // Length is the everyday timing control; Timing = Custom hands over to Hold/Release.
    result.push_back(std::make_unique<juce::AudioParameterFloat>("length", "Length",
        juce::NormalisableRange<float>(0.0f, 1.0f), beat::leveler::LengthMacro::defaultLength,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([](float value, int)
            {
                return juce::String(juce::roundToInt(Length::holdMs(value))) + " ms";
            })
            .withValueFromStringFunction([](const juce::String& text)
            {
                const auto hold = juce::jlimit(beat::leveler::LengthMacro::shortestHoldMs,
                                               beat::leveler::LengthMacro::longestHoldMs, text.getFloatValue());
                return std::log(hold / beat::leveler::LengthMacro::shortestHoldMs)
                       / std::log(beat::leveler::LengthMacro::longestHoldMs / beat::leveler::LengthMacro::shortestHoldMs);
            })));
    result.push_back(std::make_unique<juce::AudioParameterChoice>("timing", "Timing",
        juce::StringArray { "From Length", "Custom" }, 0));
    // High-pass on what the detector and the level meter hear; the audio is never filtered.
    auto lowCutRange = juce::NormalisableRange<float>(0.0f, 500.0f, 1.0f);
    lowCutRange.setSkewForCentre(80.0f);
    result.push_back(std::make_unique<juce::AudioParameterFloat>("detect_low_cut_hz", "Detect low cut",
        lowCutRange, 20.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([](float value, int)
            {
                return value < 1.0f ? juce::String("Off") : juce::String(juce::roundToInt(value)) + " Hz";
            })
            .withValueFromStringFunction([](const juce::String& text)
            {
                return text.trim().equalsIgnoreCase("off") ? 0.0f : juce::jlimit(0.0f, 500.0f, text.getFloatValue());
            })));
    result.push_back(trim("input_gain_db", "Input"));
    result.push_back(trim("output_gain_db", "Output"));
    return { result.begin(), result.end() };
}

void BeatVolumetricAudioProcessor::prepareToPlay(double sampleRate, int maximumBlock)
{
    // Gain per output sample for the scope; a larger host block skips the curve, not the audio.
    appliedGain.assign(static_cast<std::size_t>(std::max(maximumBlock, 8192)), 1.0f);
    leveler.prepare(sampleRate, static_cast<std::size_t>(getTotalNumInputChannels()));
    leveler.reset();
    hitTelemetry.clear();
    hitScope.prepare(sampleRate, leveler.latencySamples());
    inputLevels.reset();
    outputLevels.reset();
    inputGain.prepare(sampleRate);
    outputGain.prepare(sampleRate);
    inputGain.reset(inputGainParameter != nullptr ? inputGainParameter->load(std::memory_order_relaxed) : 0.0f);
    outputGain.reset(outputGainParameter != nullptr ? outputGainParameter->load(std::memory_order_relaxed) : 0.0f);
    inputCounter = 0;
    setLatencySamples(static_cast<int>(leveler.latencySamples()));
}

void BeatVolumetricAudioProcessor::releaseResources()
{
    leveler.reset();
    hitTelemetry.clear();
    hitScope.reset();
    inputCounter = 0;
}

bool BeatVolumetricAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto input = layouts.getMainInputChannelSet();
    return input == layouts.getMainOutputChannelSet()
           && (input == juce::AudioChannelSet::mono() || input == juce::AudioChannelSet::stereo());
}

namespace
{

beat::leveler::LevelingMode modeFor(float choice) noexcept
{
    if (choice > 1.5f)
        return beat::leveler::LevelingMode::liftQuiet;
    return choice > 0.5f ? beat::leveler::LevelingMode::cutLoud : beat::leveler::LevelingMode::both;
}

// Mono measures Left, Right or (L+R)/2; Stereo measures both channels, or the louder one with Peak.
beat::leveler::DetectionSource sourceFor(bool mono, int monoChannel, bool peak) noexcept
{
    if (mono)
        return monoChannel == 0   ? beat::leveler::DetectionSource::left
               : monoChannel == 1 ? beat::leveler::DetectionSource::right
                                  : beat::leveler::DetectionSource::mid;
    return peak ? beat::leveler::DetectionSource::peak : beat::leveler::DetectionSource::stereo;
}

} // namespace

void BeatVolumetricAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ignoreUnused(midi);
    juce::ScopedNoDenormals noDenormals;
    for (int channel = getTotalNumInputChannels(); channel < getTotalNumOutputChannels(); ++channel)
        buffer.clear(channel, 0, buffer.getNumSamples());
    const auto sampleCount = buffer.getNumSamples();
    const auto inputChannels = getTotalNumInputChannels();
    if (inputChannels > 0 && sampleCount > 0)
    {
        inputGain.process(buffer.getArrayOfWritePointers(), static_cast<std::size_t>(inputChannels),
                          static_cast<std::size_t>(sampleCount),
                          inputGainParameter != nullptr ? inputGainParameter->load(std::memory_order_relaxed) : 0.0f);
        hitScope.noteDry(buffer.getReadPointer(0),
                         inputChannels > 1 ? buffer.getReadPointer(1) : nullptr,
                         static_cast<std::size_t>(sampleCount),
                         inputCounter);
        inputLevels.note(buffer.getArrayOfReadPointers(),
                         static_cast<std::size_t>(inputChannels),
                         static_cast<std::size_t>(sampleCount));
    }
    const beat::leveler::LevelerParameters levelerParameters {
        strengthParameter != nullptr ? strengthParameter->load(std::memory_order_relaxed) : 0.5f,
        targetModeParameter == nullptr || targetModeParameter->load(std::memory_order_relaxed) < 0.5f,
        targetDbfsParameter != nullptr ? targetDbfsParameter->load(std::memory_order_relaxed) : -12.0f,
        mixParameter != nullptr ? mixParameter->load(std::memory_order_relaxed) : 1.0f,
        6.0f,
        12.0f,
        effectiveHoldMs(),
        effectiveReleaseMs(),
        releaseCurveParameter != nullptr && releaseCurveParameter->load(std::memory_order_relaxed) > 0.5f
            ? beat::leveler::ReleaseCurve::curved
            : beat::leveler::ReleaseCurve::linear,
        modeFor(modeParameter != nullptr ? modeParameter->load(std::memory_order_relaxed) : 0.0f),
        sourceFor(monoMode(), monoChannel(), peakParameter != nullptr && peakParameter->load(std::memory_order_relaxed) > 0.5f),
        lowCutParameter != nullptr ? lowCutParameter->load(std::memory_order_relaxed) : 20.0f };
    events.fill({});
    gainShown = static_cast<std::size_t>(sampleCount) <= appliedGain.size();
    const auto gainSpan = gainShown ? std::span<float>(appliedGain.data(), static_cast<std::size_t>(sampleCount))
                                    : std::span<float> {};
    const auto measurementsWritten = leveler.process(buffer.getArrayOfReadPointers(),
                                                      buffer.getArrayOfWritePointers(),
                                                      static_cast<std::size_t>(buffer.getNumSamples()),
                                                      levelerParameters, events, measurements, gainSpan);
    for (const auto& event : events)
    {
        if (event.id != 0)
        {
            hitCount.fetch_add(1, std::memory_order_relaxed);
            confidence.store(event.confidence, std::memory_order_relaxed);
            onsetSample.store(event.onsetSample, std::memory_order_relaxed);
        }
    }
    for (std::size_t index = 0; index < measurementsWritten; ++index)
        lastPeak.store(db(measurements[index].peak), std::memory_order_relaxed);
    for (const auto& decision : leveler.decisions())
        hitTelemetry.push(decision.onsetSample, decision.measuredDb, decision.gainDb, decision.targetDb);
    if (inputChannels > 0 && sampleCount > 0)
    {
        HitScope::Clock clock;
        if (auto* playHead = getPlayHead())
        {
            if (const auto position = playHead->getPosition(); position.hasValue())
            {
                const auto bpm = position->getBpm();
                const auto ppq = position->getPpqPosition();
                if (bpm.hasValue() && ppq.hasValue() && *bpm > 1.0)
                {
                    clock.musical = true;
                    clock.playing = position->getIsPlaying();
                    clock.bpm = *bpm;
                    clock.ppq = *ppq;
                    if (const auto signature = position->getTimeSignature();
                        signature.hasValue() && signature->denominator > 0)
                        clock.quartersPerBar = static_cast<double>(signature->numerator) * 4.0
                                               / static_cast<double>(signature->denominator);
                }
            }
        }
        outputGain.process(buffer.getArrayOfWritePointers(), static_cast<std::size_t>(inputChannels),
                           static_cast<std::size_t>(sampleCount),
                           outputGainParameter != nullptr ? outputGainParameter->load(std::memory_order_relaxed) : 0.0f);
        hitScope.noteWet(buffer.getReadPointer(0),
                         inputChannels > 1 ? buffer.getReadPointer(1) : nullptr,
                         static_cast<std::size_t>(sampleCount),
                         inputCounter,
                         clock,
                         gainShown ? appliedGain.data() : nullptr,
                         !monoMode()            ? HitScope::Lanes::stereo
                         : monoChannel() == 0 ? HitScope::Lanes::left
                         : monoChannel() == 1 ? HitScope::Lanes::right
                                              : HitScope::Lanes::mix);
        outputLevels.note(buffer.getArrayOfReadPointers(),
                          static_cast<std::size_t>(inputChannels),
                          static_cast<std::size_t>(sampleCount));
        inputCounter += sampleCount;
    }
    gain.store(leveler.lastGainDb(), std::memory_order_relaxed);
    events.fill({});
}

namespace
{

bool customTiming(const std::atomic<float>* timing) noexcept
{
    return timing != nullptr && timing->load(std::memory_order_relaxed) > 0.5f;
}

float lengthValue(const std::atomic<float>* length) noexcept
{
    return length != nullptr ? length->load(std::memory_order_relaxed) : beat::leveler::LengthMacro::defaultLength;
}

} // namespace

float BeatVolumetricAudioProcessor::effectiveHoldMs() const noexcept
{
    if (customTiming(timingParameter))
        return holdParameter != nullptr ? holdParameter->load(std::memory_order_relaxed) : 120.0f;
    return Length::holdMs(lengthValue(lengthParameter));
}

float BeatVolumetricAudioProcessor::effectiveReleaseMs() const noexcept
{
    if (customTiming(timingParameter))
        return releaseParameter != nullptr ? releaseParameter->load(std::memory_order_relaxed) : 60.0f;
    return Length::releaseMs(lengthValue(lengthParameter));
}

juce::AudioProcessorEditor* BeatVolumetricAudioProcessor::createEditor()
{
    return new BeatVolumetricAudioProcessorEditor(*this);
}

void BeatVolumetricAudioProcessor::getStateInformation(juce::MemoryBlock& destination)
{
    copyXmlToBinary(*parameters.copyState().createXml(), destination);
}

void BeatVolumetricAudioProcessor::setStateInformation(const void* data, int size)
{
    auto xml = getXmlFromBinary(data, size);
    if (xml == nullptr || !xml->hasTagName(parameters.state.getType()))
        return;
    auto tree = juce::ValueTree::fromXml(*xml);
    const auto timing = tree.getChildWithProperty("id", "timing");
    const auto hold = tree.getChildWithProperty("id", "hold_ms");
    const auto release = tree.getChildWithProperty("id", "release_ms");
    if (state_migration::opensInCustomTiming(timing.isValid(),
                                             hold.isValid(), static_cast<float>(hold.getProperty("value", state_migration::legacyHoldDefaultMs)),
                                             release.isValid(),
                                             static_cast<float>(release.getProperty("value", state_migration::legacyReleaseDefaultMs))))
    {
        juce::ValueTree custom("PARAM");
        custom.setProperty("id", "timing", nullptr);
        custom.setProperty("value", 1.0, nullptr);
        tree.appendChild(custom, nullptr);
    }
    const auto legacySource = tree.getChildWithProperty("id", "detect_source");
    if (legacySource.isValid() && !tree.getChildWithProperty("id", "channel_mode").isValid())
    {
        const auto settings = state_migration::fromDetectSource(static_cast<float>(legacySource.getProperty("value", 0.0)));
        for (const auto& [id, value] : { std::pair { "channel_mode", settings.channelMode },
                                         std::pair { "detect_peak", settings.detectPeak } })
        {
            juce::ValueTree parameter("PARAM");
            parameter.setProperty("id", id, nullptr);
            parameter.setProperty("value", value, nullptr);
            tree.appendChild(parameter, nullptr);
        }
        tree.removeChild(legacySource, nullptr);
    }
    parameters.replaceState(tree);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new BeatVolumetricAudioProcessor();
}
