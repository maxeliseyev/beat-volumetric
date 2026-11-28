#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace volumetric::theme
{

// One palette for the whole editor. Mint is what you set and what goes in;
// amber is what the plugin changed and what comes out.
inline const juce::Colour background { 0xff1a1c1f };
inline const juce::Colour header { 0xff121315 };
inline const juce::Colour display { 0xff0f1012 };
inline const juce::Colour rule { 0xff353a40 };
inline const juce::Colour faint { 0xff262a2f };
inline const juce::Colour text { 0xffd9dee4 };
inline const juce::Colour dim { 0xff7c858f };
inline const juce::Colour accent { 0xff6dd3b5 };
inline const juce::Colour accentDeep { 0xff3f9e88 };
inline const juce::Colour amber { 0xffffc233 };
inline const juce::Colour hot { 0xffe0654f };

// Space for a slider's value readout, to the right of its track.
inline constexpr int readoutWidth = 76;
inline constexpr int readoutGap = 14;

juce::Font labelFont(float height = 12.0f);
juce::Font readoutFont(float height = 13.0f);

// Meter scale: 0 dB at the top, -60 dB at the bottom, the loud end stretched.
float meterPosition(float decibels) noexcept;

} // namespace volumetric::theme

class VolumetricLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    VolumetricLookAndFeel();

    juce::Slider::SliderLayout getSliderLayout(juce::Slider&) override;
    juce::Label* createSliderTextBox(juce::Slider&) override;
    void drawLinearSlider(juce::Graphics&, int x, int y, int width, int height,
                          float sliderPos, float minSliderPos, float maxSliderPos,
                          juce::Slider::SliderStyle, juce::Slider&) override;
    void drawRotarySlider(juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                          float startAngle, float endAngle, juce::Slider&) override;
    void drawLabel(juce::Graphics&, juce::Label&) override;
    void fillTextEditorBackground(juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawTextEditorOutline(juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&,
                              bool highlighted, bool down) override;
    juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    juce::Rectangle<int> getTooltipBounds(const juce::String&, juce::Point<int>, juce::Rectangle<int>) override;
    void drawTooltip(juce::Graphics&, const juce::String&, int width, int height) override;
};
