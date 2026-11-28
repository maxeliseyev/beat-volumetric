#include "PluginEditor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace
{

constexpr int editorWidth = 1100;
constexpr int editorHeight = 640;
constexpr int advancedHeight = 186;
constexpr int channelHeaderWidth = 160;
constexpr int monoChannelWidth = 138;
constexpr int headerHeight = 48;
constexpr float timerSeconds = 1.0f / 30.0f;

float deviation(const float* values, std::size_t count)
{
    if (count < 2)
        return 0.0f;
    double sum = 0.0;
    for (std::size_t index = 0; index < count; ++index)
        sum += values[index];
    const auto mean = sum / static_cast<double>(count);
    double energy = 0.0;
    for (std::size_t index = 0; index < count; ++index)
    {
        const auto delta = static_cast<double>(values[index]) - mean;
        energy += delta * delta;
    }
    return static_cast<float>(std::sqrt(energy / static_cast<double>(count)));
}

// Uneven bars trimmed to one line: the plugin's mark.
void drawMark(juce::Graphics& graphics, juce::Rectangle<float> area)
{
    using namespace volumetric::theme;
    constexpr std::array<float, 5> heights { 0.55f, 0.95f, 0.35f, 0.8f, 0.6f };
    const auto line = area.getBottom() - area.getHeight() * 0.6f;
    const auto width = area.getWidth() / static_cast<float>(heights.size() * 2 - 1);
    for (std::size_t index = 0; index < heights.size(); ++index)
    {
        const auto x = area.getX() + static_cast<float>(index * 2) * width;
        const auto top = area.getBottom() - area.getHeight() * heights[index];
        graphics.setColour(accent);
        graphics.fillRect(juce::Rectangle<float>::leftTopRightBottom(x, std::max(top, line), x + width, area.getBottom()));
        if (top < line)
        {
            graphics.setColour(amber.withAlpha(0.35f));
            graphics.fillRect(juce::Rectangle<float>::leftTopRightBottom(x, top, x + width, line));
        }
    }
    graphics.setColour(amber);
    graphics.fillRect(area.getX() - 2.0f, line - 0.75f, area.getWidth() + 4.0f, 1.5f);
}

juce::String legendFor(juce::Slider& slider, double value)
{
    return slider.getTextFromValue(value).removeCharacters(" ");
}

} // namespace

BeatVolumetricAudioProcessorEditor::BeatVolumetricAudioProcessorEditor(BeatVolumetricAudioProcessor& value)
    : AudioProcessorEditor(&value), volumetricProcessor(value)
{
    setLookAndFeel(&lookAndFeel);

    for (auto* slider : { &targetLevel, &autoLevel, &hold, &release, &followHold, &followRelease, &mix })
    {
        slider->setSliderStyle(juce::Slider::LinearHorizontal);
        slider->setTextBoxStyle(juce::Slider::TextBoxRight, false, volumetric::theme::readoutWidth, 22);
        slider->setScrollWheelEnabled(true);
        addAndMakeVisible(*slider);
    }
    for (auto* knob : { &amount, &length, &lowCut })
    {
        knob->setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        knob->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 90, 22);
        knob->setRotaryParameters(juce::degreesToRadians(225.0f), juce::degreesToRadians(495.0f), true);
        knob->setScrollWheelEnabled(true);
        knob->getProperties().set("fromStart", true);
        addAndMakeVisible(*knob);
    }
    amount.setTooltip("How far each hit moves towards the middle of recent hits. 0 % leaves hits alone, 100 % makes them all the same level.");
    length.setTooltip("How much of each hit is corrected. Short touches only the attack; long holds the level through the body and early tail. Sets Hold and Release together.");
    lowCut.setTooltip("High-pass on what the detector and the level hear, 0-500 Hz; the sound is not filtered. Low settings keep the kick's body in the level; raise it on a snare or tom track so kick bleed stops triggering and counting. Double-click for 20 Hz.");
    lowCut.setDoubleClickReturnValue(true, 20.0);
    // Touching Length takes timing back from Custom.
    length.onDragStart = [this]
    {
        if (customTiming)
            if (auto* timing = volumetricProcessor.state().getParameter("timing"))
            {
                timing->beginChangeGesture();
                timing->setValueNotifyingHost(timing->convertTo0to1(0.0f));
                timing->endChangeGesture();
            }
    };
    targetLevel.setTooltip("How loud every hit should be, measured over its first 30 ms.");
    autoLevel.setTooltip("Auto follows the middle of recent hits. Switch Target to Manual to set it yourself.");
    hold.setTooltip("How long each hit keeps its corrected level after the onset, in ms.");
    release.setTooltip("How long the level takes to glide back to the original after Hold, in ms.");
    mix.setTooltip("Blend of the original and the leveled signal, on the same delayed time base.");

    // In Length timing the Hold and Release rows show the values Length chose.
    followHold.setRange(20.0, 400.0, 1.0);
    followHold.setTextValueSuffix(" ms");
    followRelease.setRange(1.0, 200.0, 1.0);
    followRelease.setTextValueSuffix(" ms");
    for (auto* follow : { &followHold, &followRelease })
    {
        follow->setNumDecimalPlacesToDisplay(0);
        follow->getProperties().set("follow", true);
        follow->setTextBoxIsEditable(false);
        follow->setInterceptsMouseClicks(false, false);
        follow->setTooltip("Set by Length. Switch Timing to Custom to set Hold and Release yourself.");
    }

    autoLevel.setRange(-60.0, 0.0, 0.1);
    autoLevel.setTextValueSuffix(" dB");
    autoLevel.setNumDecimalPlacesToDisplay(1);
    autoLevel.setValue(-12.0, juce::dontSendNotification);
    autoLevel.getProperties().set("follow", true);
    // A disabled slider greys out and reads as bypass. Keep the paint live and ignore the mouse.
    autoLevel.setTextBoxIsEditable(false);
    autoLevel.setInterceptsMouseClicks(false, false);

    for (auto* trim : { &inputTrim, &outputTrim })
    {
        trim->setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        trim->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 80, 18);
        trim->setRotaryParameters(juce::degreesToRadians(225.0f), juce::degreesToRadians(495.0f), true);
        trim->setDoubleClickReturnValue(true, 0.0);
        trim->setScrollWheelEnabled(true);
        addAndMakeVisible(*trim);
    }
    outputTrim.getProperties().set("output", true);
    inputTrim.setTooltip("Input gain before the leveler, in dB. It changes what the detector and the Level see. Double-click for 0 dB.");
    outputTrim.setTooltip("Output gain after the leveler, in dB, to match the result to the session. Double-click for 0 dB.");

    auto& state = volumetricProcessor.state();
    inputTrimAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, "input_gain_db", inputTrim);
    outputTrimAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, "output_gain_db", outputTrim);
    strengthAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, "strength", amount);
    lengthAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, "length", length);
    lowCutAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, "detect_low_cut_hz", lowCut);
    targetAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, "target_dbfs", targetLevel);
    holdAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, "hold_ms", hold);
    releaseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, "release_ms", release);
    mixAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, "mix", mix);

    releaseCurve = segments("release_curve", { "Linear", "Curved" });
    releaseCurve->setTooltip("Linear returns at a steady rate. Curved eases out of Hold and into the original level.");
    levelingMode = segments("mode", { "Both", "Cut loud", "Lift quiet" });
    levelingMode->setTooltip("Both levels in both directions. Cut loud only turns loud hits down to the level. Lift quiet only turns quiet hits up.");
    channelMode = segments("channel_mode", { "Stereo", "Mono" });
    channelMode->setTooltip("Stereo measures both channels and shows left and right in the scope. Mono measures one signal (Left, Right or L+R) and shows one line; with L+R an out-of-phase hit cancels. The gain is always the same on both channels.");
    monoChannel = segments("mono_channel", { "L", "R", "L+R" });
    monoChannel->setTooltip("Mono only: which channel of a stereo input the plugin listens to. L or R uses that side alone, L+R their mix. The gain still goes on both channels.");
    channelMode->onChange = [this](int index)
    {
        peakButton.setEnabled(index == 0);
        monoChannel->setVisible(index == 1);
        repaint();
    };
    monoChannel->setVisible(channelMode->selectedIndex() == 1);
    peakButton.setButtonText("Peak");
    peakButton.setClickingTogglesState(true);
    peakButton.setTooltip("Stereo only: detect and measure on the louder channel at each moment instead of both channels together.");
    addAndMakeVisible(peakButton);
    peakAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(state, "detect_peak", peakButton);
    peakButton.setEnabled(channelMode->selectedIndex() == 0);
    targetMode = segments("target_mode", { "Auto", "Manual" });
    targetMode->setTooltip("Auto aims at the middle of recent hits. Manual uses the Level you set.");
    targetMode->onChange = [this](int index) { showManualTarget(index == 1); };
    timingMode = segments("timing", { "From Length", "Custom" });
    timingMode->setTooltip("From Length sets Hold and Release with the Length knob. Custom uses the Hold and Release sliders.");
    timingMode->onChange = [this](int index) { showCustomTiming(index == 1); };

    advancedButton.setButtonText("Advanced");
    advancedButton.setTooltip("Target, Level, Hold, Release, Curve and Peak.");
    advancedButton.onClick = [this] { setAdvancedOpen(!advancedOpen); };
    addAndMakeVisible(advancedButton);

    addAndMakeVisible(inputMeter);
    addAndMakeVisible(outputMeter);
    addAndMakeVisible(gainMeter);
    addAndMakeVisible(scope);

    hitsText = "0";
    peakText = juce::String::fromUTF8("—");
    spreadText = juce::String::fromUTF8("—");
    showManualTarget(targetMode->selectedIndex() == 1);
    showCustomTiming(timingMode->selectedIndex() == 1);
    setAdvancedOpen(static_cast<bool>(state.state.getProperty("editor_advanced", false)));
    startTimerHz(30);
}

BeatVolumetricAudioProcessorEditor::~BeatVolumetricAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

std::unique_ptr<ChoiceSegments> BeatVolumetricAudioProcessorEditor::segments(const juce::String& id,
                                                                             const juce::StringArray& labels)
{
    auto* parameter = volumetricProcessor.state().getParameter(id);
    jassert(parameter != nullptr);
    auto result = std::make_unique<ChoiceSegments>(*parameter, labels);
    addAndMakeVisible(*result);
    return result;
}

void BeatVolumetricAudioProcessorEditor::setAdvancedOpen(bool open)
{
    advancedOpen = open;
    volumetricProcessor.state().state.setProperty("editor_advanced", open, nullptr);
    advancedButton.setToggleState(open, juce::dontSendNotification);
    advancedButton.setButtonText(juce::String::fromUTF8(open ? "Advanced  ▴" : "Advanced  ▾"));
    showManualTarget(manualTarget);
    showCustomTiming(customTiming);
    for (juce::Component* control : { static_cast<juce::Component*>(targetMode.get()), static_cast<juce::Component*>(timingMode.get()),
                                      static_cast<juce::Component*>(releaseCurve.get()), static_cast<juce::Component*>(&peakButton) })
        control->setVisible(open);
    const auto height = editorHeight + (open ? advancedHeight : 0);
    if (getHeight() != height)
        setSize(editorWidth, height);
    else
        resized();
    repaint();
}

void BeatVolumetricAudioProcessorEditor::showCustomTiming(bool custom)
{
    customTiming = custom;
    hold.setVisible(advancedOpen && custom);
    release.setVisible(advancedOpen && custom);
    followHold.setVisible(advancedOpen && !custom);
    followRelease.setVisible(advancedOpen && !custom);
    length.getProperties().set("inactive", custom);
    length.repaint();
    repaint();
}

void BeatVolumetricAudioProcessorEditor::showManualTarget(bool manual)
{
    manualTarget = manual;
    targetLevel.setVisible(advancedOpen && manual);
    autoLevel.setVisible(advancedOpen && !manual);
    statusText = manual ? "Level sets how loud every hit should be." : "Auto aims at the middle of recent hits.";
    repaint();
}

void BeatVolumetricAudioProcessorEditor::paint(juce::Graphics& graphics)
{
    using namespace volumetric::theme;
    graphics.fillAll(background);

    graphics.setColour(header);
    graphics.fillRect(headerArea);
    graphics.setColour(rule);
    graphics.fillRect(headerArea.getX(), headerArea.getBottom() - 1, headerArea.getWidth(), 1);

    auto brand = headerArea.reduced(18, 0);
    drawMark(graphics, brand.removeFromLeft(26).withSizeKeepingCentre(26, 22).toFloat());
    brand.removeFromLeft(12);
    graphics.setColour(text);
    graphics.setFont(labelFont(19.0f).withExtraKerningFactor(0.1f));
    const auto wordmark = juce::String("BEAT VOLUMETRIC");
    const auto wordmarkWidth = juce::roundToInt(juce::GlyphArrangement::getStringWidth(graphics.getCurrentFont(), wordmark)) + 4;
    graphics.drawText(wordmark, brand.removeFromLeft(wordmarkWidth), juce::Justification::centredLeft);
    brand.removeFromLeft(12);
    graphics.setColour(dim);
    graphics.setFont(labelFont(11.0f));
    graphics.drawText("HIT LEVELER", brand.removeFromLeft(100), juce::Justification::centredLeft);
    graphics.setFont(readoutFont(11.0f));
    graphics.drawText("v" + juce::String(JucePlugin_VersionString) + " DEV", brand.removeFromRight(110),
                      juce::Justification::centredRight);
    brand.removeFromRight(channelHeaderWidth + monoChannelWidth + 24);
    graphics.setColour(text.withAlpha(0.75f));
    graphics.setFont(juce::FontOptions(13.0f));
    graphics.drawText(statusText, brand, juce::Justification::centred);

    // Section heading with rules either side.
    graphics.setFont(labelFont(13.0f).withExtraKerningFactor(0.12f));
    const auto heading = juce::String("HIT LEVELING");
    const auto headingWidth = juce::roundToInt(juce::GlyphArrangement::getStringWidth(graphics.getCurrentFont(), heading)) + 24;
    graphics.setColour(rule);
    const auto ruleY = static_cast<float>(sectionArea.getCentreY());
    graphics.fillRect(juce::Rectangle<float>(static_cast<float>(sectionArea.getX()) + 40.0f, ruleY,
                                             static_cast<float>(sectionArea.getWidth() - headingWidth) * 0.5f - 40.0f, 1.0f));
    graphics.fillRect(juce::Rectangle<float>(static_cast<float>(sectionArea.getCentreX() + headingWidth / 2), ruleY,
                                             static_cast<float>(sectionArea.getWidth() - headingWidth) * 0.5f - 40.0f, 1.0f));
    graphics.setColour(text);
    graphics.drawText(heading, sectionArea, juce::Justification::centred);

    for (const auto& caption : captions)
    {
        graphics.setColour(caption.small ? dim : text);
        graphics.setFont(caption.small ? readoutFont(10.5f) : labelFont(12.0f));
        graphics.drawText(caption.text, caption.area, caption.justification);
    }

    // Rule either side of the Advanced button.
    graphics.setColour(rule);
    graphics.fillRect(advancedRuleArea.getX(), advancedRuleArea.getCentreY(),
                      advancedButton.getX() - 10 - advancedRuleArea.getX(), 1);
    graphics.fillRect(advancedButton.getRight() + 10, advancedRuleArea.getCentreY(),
                      advancedRuleArea.getRight() - advancedButton.getRight() - 10, 1);

    if (!advancedOpen)
        return paintStatus(graphics);

    // Level: its caption and travel change with the target mode.
    graphics.setColour(text);
    graphics.setFont(labelFont(12.0f));
    graphics.drawText(manualTarget ? "LEVEL" : juce::String::fromUTF8("LEVEL  ·  AUTO"), levelCaptionArea, juce::Justification::centredLeft);
    auto& level = manualTarget ? targetLevel : autoLevel;
    graphics.setColour(dim);
    graphics.setFont(readoutFont(10.5f));
    graphics.drawText(legendFor(level, level.getMinimum()), levelLegendArea, juce::Justification::centredLeft);
    graphics.drawText(legendFor(level, level.getMaximum()), levelLegendArea, juce::Justification::centredRight);
    paintStatus(graphics);
}

void BeatVolumetricAudioProcessorEditor::paintStatus(juce::Graphics& graphics)
{
    using namespace volumetric::theme;
    // Status strip.
    graphics.setColour(header);
    graphics.fillRect(statusArea);
    graphics.setColour(rule);
    graphics.drawRect(statusArea, 1);
    auto strip = statusArea.reduced(12, 0);
    auto field = [&](const juce::String& name, const juce::String& value, int width, juce::Colour colour)
    {
        auto cell = strip.removeFromLeft(width);
        graphics.setColour(dim);
        graphics.setFont(labelFont(10.5f));
        graphics.drawText(name, cell.removeFromLeft(juce::roundToInt(
                                    juce::GlyphArrangement::getStringWidth(graphics.getCurrentFont(), name)) + 8),
                          juce::Justification::centredLeft);
        graphics.setColour(colour);
        graphics.setFont(readoutFont(12.0f));
        graphics.drawText(value, cell, juce::Justification::centredLeft);
    };
    field("HITS", hitsText, 120, text);
    field("PEAK", peakText, 150, text);
    field("SPREAD", spreadText, 220, amber);
}

void BeatVolumetricAudioProcessorEditor::resized()
{
    auto area = getLocalBounds();
    headerArea = area.removeFromTop(headerHeight);
    // Stereo / Mono, then the Mono channel choice, which shows only in Mono.
    auto channels = headerArea.reduced(18, 0).withTrimmedRight(110 + 12);
    monoChannel->setBounds(channels.removeFromRight(monoChannelWidth).withSizeKeepingCentre(monoChannelWidth, 26));
    channels.removeFromRight(8);
    channelMode->setBounds(channels.removeFromRight(channelHeaderWidth).withSizeKeepingCentre(channelHeaderWidth, 26));
    area.reduce(16, 14);

    captions.clear();
    auto placeMeter = [&](juce::Rectangle<int> column, LevelMeter& meter, juce::Slider& trim, const juce::String& name)
    {
        auto knob = column.removeFromBottom(108);
        knob.removeFromTop(10);
        captions.push_back({ knob.removeFromTop(16), name });
        trim.setBounds(knob.withSizeKeepingCentre(84, knob.getHeight()));
        meter.setBounds(column);
    };
    placeMeter(area.removeFromLeft(96), inputMeter, inputTrim, "IN GAIN");
    area.removeFromLeft(18);
    auto outputColumn = area.removeFromRight(96);
    placeMeter(outputColumn, outputMeter, outputTrim, "OUT GAIN");
    area.removeFromRight(8);
    gainMeter.setBounds(area.removeFromRight(56).withTrimmedBottom(108));
    area.removeFromRight(18);

    statusArea = area.removeFromBottom(26);
    area.removeFromBottom(10);
    sectionArea = area.removeFromTop(22);
    area.removeFromTop(6);

    // The two everyday controls, then Mode and Dry/Wet.
    auto main = area.removeFromTop(176);
    auto placeKnob = [&](juce::Rectangle<int> cell, juce::Slider& knob, const juce::String& name, const juce::String& hint)
    {
        captions.push_back({ cell.removeFromTop(18), name });
        captions.push_back({ cell.removeFromBottom(16), hint, juce::Justification::centred, true });
        knob.setBounds(cell.withSizeKeepingCentre(std::min(cell.getWidth(), 150), cell.getHeight()));
    };
    placeKnob(main.removeFromLeft(160), amount, "AMOUNT", "HOW FAR HITS MOVE");
    main.removeFromLeft(6);
    placeKnob(main.removeFromLeft(160), length, "LENGTH", juce::String::fromUTF8("ATTACK ↔ WHOLE HIT"));
    main.removeFromLeft(6);
    placeKnob(main.removeFromLeft(160), lowCut, "DETECT LOW CUT", "WHAT THE DETECTOR HEARS");
    main.removeFromLeft(24);
    main.removeFromTop(18);
    captions.push_back({ main.removeFromTop(18), "MODE", juce::Justification::centredLeft });
    levelingMode->setBounds(main.removeFromTop(28).reduced(0, 1));
    main.removeFromTop(22);
    captions.push_back({ main.removeFromTop(18), "DRY / WET", juce::Justification::centredLeft });
    mix.setBounds(main.removeFromTop(26));
    const auto mixLegend = main.removeFromTop(14).withTrimmedRight(volumetric::theme::readoutWidth + volumetric::theme::readoutGap);
    captions.push_back({ mixLegend, legendFor(mix, mix.getMinimum()), juce::Justification::centredLeft, true });
    captions.push_back({ mixLegend, legendFor(mix, mix.getMaximum()), juce::Justification::centredRight, true });

    area.removeFromTop(8);
    advancedRuleArea = area.removeFromTop(26);
    advancedButton.setBounds(advancedRuleArea.withSizeKeepingCentre(150, 24));
    area.removeFromTop(10);

    if (advancedOpen)
    {
        auto panel = area.removeFromTop(advancedHeight - 6);
        const auto columnGap = 36;
        const auto columnWidth = (panel.getWidth() - columnGap) / 2;
        auto placeCell = [&](juce::Rectangle<int> cell, const juce::String& name, std::initializer_list<juce::Slider*> sliders)
        {
            auto caption = cell.removeFromTop(18);
            auto track = cell.removeFromTop(26);
            auto legend = cell.removeFromTop(14).withTrimmedRight(volumetric::theme::readoutWidth + volumetric::theme::readoutGap);
            if (name.isNotEmpty())
                captions.push_back({ caption, name, juce::Justification::centredLeft });
            auto* first = *sliders.begin();
            for (auto* slider : sliders)
                slider->setBounds(track);
            if (name.isNotEmpty())
            {
                captions.push_back({ legend, legendFor(*first, first->getMinimum()), juce::Justification::centredLeft, true });
                captions.push_back({ legend, legendFor(*first, first->getMaximum()), juce::Justification::centredRight, true });
            }
            return std::pair { caption, legend };
        };

        auto row = panel.removeFromTop(60);
        auto left = row.removeFromLeft(columnWidth);
        row.removeFromLeft(columnGap);
        captions.push_back({ left.removeFromTop(18), "TARGET", juce::Justification::centredLeft });
        targetMode->setBounds(left.removeFromTop(28).withTrimmedRight(volumetric::theme::readoutWidth + volumetric::theme::readoutGap).reduced(0, 1));
        const auto [levelCaption, levelLegend] = placeCell(row, {}, { &targetLevel, &autoLevel });
        levelCaptionArea = levelCaption;
        levelLegendArea = levelLegend;

        row = panel.removeFromTop(60);
        left = row.removeFromLeft(columnWidth);
        row.removeFromLeft(columnGap);
        placeCell(left, "HOLD", { &hold, &followHold });
        placeCell(row, "RELEASE", { &release, &followRelease });

        row = panel.removeFromTop(48);
        const auto third = (row.getWidth() - 36) / 3;
        auto placeChoice = [&](int width, const juce::String& name, ChoiceSegments& control)
        {
            auto cell = row.removeFromLeft(width);
            captions.push_back({ cell.removeFromTop(18), name, juce::Justification::centredLeft });
            control.setBounds(cell.removeFromTop(28).reduced(0, 1));
            row.removeFromLeft(18);
        };
        placeChoice(third, "TIMING", *timingMode);
        placeChoice(third, "RELEASE CURVE", *releaseCurve);
        auto detect = row;
        captions.push_back({ detect.removeFromTop(18), "DETECT", juce::Justification::centredLeft });
        peakButton.setBounds(detect.removeFromTop(28).withWidth(std::min(detect.getWidth(), 120)).reduced(0, 1));
        area.removeFromTop(6);
    }
    else
    {
        levelCaptionArea = {};
        levelLegendArea = {};
    }

    scope.setBounds(area);
}

void BeatVolumetricAudioProcessorEditor::timerCallback()
{
    inputMeter.push(volumetricProcessor.takeInputLevels(), timerSeconds);
    outputMeter.push(volumetricProcessor.takeOutputLevels(), timerSeconds);
    gainMeter.push(volumetricProcessor.lastGainDb(), timerSeconds);

    std::array<HitTelemetrySample, 16> marks {};
    const auto markCount = volumetricProcessor.copyHits(marks.data(), marks.size());
    std::sort(marks.begin(), marks.begin() + static_cast<std::ptrdiff_t>(markCount),
              [](const HitTelemetrySample& left, const HitTelemetrySample& right)
              {
                  return left.onsetSample < right.onsetSample;
              });

    std::array<float, 16> before {};
    std::array<float, 16> after {};
    for (std::size_t index = 0; index < markCount; ++index)
    {
        before[index] = marks[index].measuredDb;
        after[index] = marks[index].measuredDb + marks[index].gainDb;
    }
    HitScope::Frame frame;
    if (volumetricProcessor.copyScope(frame))
        scope.setFrame(frame);

    followHold.setValue(volumetricProcessor.effectiveHoldMs(), juce::dontSendNotification);
    followRelease.setValue(volumetricProcessor.effectiveReleaseMs(), juce::dontSendNotification);

    auto nextStatus = statusText;
    if (!manualTarget)
    {
        if (markCount > 0)
        {
            const auto target = marks[markCount - 1].targetDb;
            autoLevel.setValue(target, juce::dontSendNotification);
            nextStatus = "Auto aims at " + juce::String(target, 1) + " dB, the middle of recent hits.";
        }
        else
        {
            nextStatus = "Auto aims at the middle of recent hits.";
        }
    }

    const auto nextHits = juce::String(static_cast<juce::int64>(volumetricProcessor.detectedHits()));
    const auto peak = volumetricProcessor.lastPeakDbfs();
    const auto nextPeak = peak > -200.0f ? juce::String(peak, 1) + " dBFS" : juce::String::fromUTF8("—");
    const auto nextSpread = markCount >= 2
                                ? juce::String(deviation(before.data(), markCount), 1) + juce::String::fromUTF8(" → ")
                                      + juce::String(deviation(after.data(), markCount), 1) + " dB"
                                : juce::String::fromUTF8("—");
    if (nextStatus != statusText)
    {
        statusText = nextStatus;
        repaint(headerArea);
    }
    if (nextHits != hitsText || nextPeak != peakText || nextSpread != spreadText)
    {
        hitsText = nextHits;
        peakText = nextPeak;
        spreadText = nextSpread;
        repaint(statusArea);
    }
}
