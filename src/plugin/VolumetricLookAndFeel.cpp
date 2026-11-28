#include "VolumetricLookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace volumetric::theme
{

juce::Font labelFont(float height)
{
    return juce::Font(juce::FontOptions(height, juce::Font::bold)).withExtraKerningFactor(0.06f);
}

juce::Font readoutFont(float height)
{
    return juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), height, juce::Font::plain));
}

float meterPosition(float decibels) noexcept
{
    const auto depth = std::clamp(-decibels, 0.0f, 60.0f) / 60.0f;
    return 1.0f - std::sqrt(depth);
}

} // namespace volumetric::theme

namespace
{

bool follows(const juce::Component& component)
{
    return static_cast<bool>(component.getProperties().getWithDefault("follow", false));
}

} // namespace

VolumetricLookAndFeel::VolumetricLookAndFeel()
{
    using namespace volumetric::theme;
    setColour(juce::ResizableWindow::backgroundColourId, background);
    setColour(juce::Label::textColourId, text);
    setColour(juce::Slider::textBoxTextColourId, text);
    setColour(juce::Slider::textBoxBackgroundColourId, background);
    setColour(juce::Slider::textBoxOutlineColourId, accent);
    setColour(juce::Slider::textBoxHighlightColourId, accentDeep);
    setColour(juce::TextEditor::backgroundColourId, display);
    setColour(juce::TextEditor::textColourId, text);
    setColour(juce::TextEditor::highlightColourId, accentDeep);
    setColour(juce::TextEditor::focusedOutlineColourId, accent);
    setColour(juce::CaretComponent::caretColourId, accent);
    setColour(juce::TextButton::buttonColourId, background);
    setColour(juce::TextButton::buttonOnColourId, accentDeep);
    setColour(juce::TextButton::textColourOffId, text);
    setColour(juce::TextButton::textColourOnId, header);
    setColour(juce::TooltipWindow::backgroundColourId, header);
    setColour(juce::TooltipWindow::textColourId, text);
    setColour(juce::TooltipWindow::outlineColourId, rule);
}

juce::Slider::SliderLayout VolumetricLookAndFeel::getSliderLayout(juce::Slider& slider)
{
    // The value is a readout beside the track, not a control on top of it.
    if (slider.isRotary())
        return LookAndFeel_V4::getSliderLayout(slider);
    juce::Slider::SliderLayout layout;
    auto bounds = slider.getLocalBounds();
    if (slider.getTextBoxPosition() != juce::Slider::NoTextBox)
    {
        layout.textBoxBounds = bounds.removeFromRight(std::min(volumetric::theme::readoutWidth, bounds.getWidth() / 3));
        bounds.removeFromRight(volumetric::theme::readoutGap);
    }
    layout.sliderBounds = bounds.reduced(2, 0);
    return layout;
}

juce::Label* VolumetricLookAndFeel::createSliderTextBox(juce::Slider& slider)
{
    auto* label = LookAndFeel_V4::createSliderTextBox(slider);
    label->setFont(volumetric::theme::readoutFont(15.0f));
    label->setJustificationType(juce::Justification::centredRight);
    label->setColour(juce::Label::backgroundColourId, volumetric::theme::background);
    label->setColour(juce::Label::outlineColourId, juce::Colours::transparentBlack);
    return label;
}

void VolumetricLookAndFeel::drawLinearSlider(juce::Graphics& graphics, int x, int y, int width, int height,
                                             float sliderPos, float, float,
                                             juce::Slider::SliderStyle style, juce::Slider& slider)
{
    using namespace volumetric::theme;
    if (style != juce::Slider::LinearHorizontal)
    {
        LookAndFeel_V4::drawLinearSlider(graphics, x, y, width, height, sliderPos, 0.0f, 0.0f, style, slider);
        return;
    }

    const auto follow = follows(slider);
    const auto centreY = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
    const auto left = static_cast<float>(x);
    const auto right = static_cast<float>(x + width);

    graphics.setColour(rule);
    graphics.fillRect(juce::Rectangle<float>(left, centreY - 0.5f, right - left, 1.0f));

    const auto lit = follow ? amber.withAlpha(0.75f) : accent;
    graphics.setColour(lit);
    graphics.fillRect(juce::Rectangle<float>(left, centreY - 1.0f, std::max(0.0f, sliderPos - left), 2.0f));

    // End stops, so the travel reads even at zero.
    graphics.setColour(rule);
    graphics.fillRect(juce::Rectangle<float>(left, centreY - 4.0f, 1.0f, 8.0f));
    graphics.fillRect(juce::Rectangle<float>(right - 1.0f, centreY - 4.0f, 1.0f, 8.0f));

    graphics.setColour(follow ? amber : text);
    graphics.fillRect(juce::Rectangle<float>(sliderPos - 1.0f, centreY - 6.0f, 2.0f, 12.0f));
}

void VolumetricLookAndFeel::drawRotarySlider(juce::Graphics& graphics, int x, int y, int width, int height,
                                             float sliderPos, float startAngle, float endAngle, juce::Slider& slider)
{
    using namespace volumetric::theme;
    const auto& properties = slider.getProperties();
    const auto inactive = static_cast<bool>(properties.getWithDefault("inactive", false));
    const auto colour = inactive ? dim
                                 : static_cast<bool>(properties.getWithDefault("output", false)) ? amber : accent;
    const auto fromStart = static_cast<bool>(properties.getWithDefault("fromStart", false));
    const auto bounds = juce::Rectangle<int>(x, y, width, height).toFloat().reduced(4.0f);
    const auto radius = std::min(bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const auto angle = startAngle + sliderPos * (endAngle - startAngle);
    const auto middle = (startAngle + endAngle) * 0.5f;
    const auto arcRadius = radius - 2.0f;

    juce::Path track;
    track.addCentredArc(centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, endAngle, true);
    graphics.setColour(rule);
    graphics.strokePath(track, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));

    // The lit arc starts at unity (top), so cut and boost read at a glance.
    juce::Path value;
    const auto origin = fromStart ? startAngle : middle;
    value.addCentredArc(centre.x, centre.y, arcRadius, arcRadius, 0.0f, std::min(origin, angle), std::max(origin, angle), true);
    graphics.setColour(colour);
    graphics.strokePath(value, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));

    const auto body = radius - 8.0f;
    graphics.setColour(faint);
    graphics.fillEllipse(centre.x - body, centre.y - body, body * 2.0f, body * 2.0f);
    graphics.setColour(rule);
    graphics.drawEllipse(centre.x - body, centre.y - body, body * 2.0f, body * 2.0f, 1.0f);

    const auto tip = centre.getPointOnCircumference(body - 3.0f, angle);
    const auto base = centre.getPointOnCircumference(body * 0.35f, angle);
    graphics.setColour(inactive ? dim : text);
    graphics.drawLine({ base, tip }, std::max(2.0f, radius * 0.05f));

    if (!fromStart)
    {
        graphics.setColour(dim);
        const auto tick = centre.getPointOnCircumference(radius + 1.0f, middle);
        graphics.fillRect(tick.x - 0.5f, tick.y - 3.0f, 1.0f, 3.0f);
    }
}

void VolumetricLookAndFeel::drawLabel(juce::Graphics& graphics, juce::Label& label)
{
    using namespace volumetric::theme;
    auto* slider = dynamic_cast<juce::Slider*>(label.getParentComponent());
    if (slider == nullptr)
    {
        LookAndFeel_V4::drawLabel(graphics, label);
        return;
    }

    if (static_cast<bool>(slider->getProperties().getWithDefault("inactive", false)))
    {
        graphics.setColour(amber);
        graphics.setFont(labelFont(11.0f));
        graphics.drawText("CUSTOM", label.getLocalBounds(), juce::Justification::centred, false);
        return;
    }
    if (!label.isBeingEdited())
    {
        graphics.setColour(follows(*slider) ? amber : text);
        graphics.setFont(readoutFont(15.0f));
        graphics.drawText(label.getText(), label.getLocalBounds(),
                          slider->isRotary() ? juce::Justification::centred : juce::Justification::centredRight, false);
    }
}

void VolumetricLookAndFeel::fillTextEditorBackground(juce::Graphics& graphics, int width, int height, juce::TextEditor&)
{
    graphics.setColour(volumetric::theme::display);
    graphics.fillRect(0, 0, width, height);
}

void VolumetricLookAndFeel::drawTextEditorOutline(juce::Graphics& graphics, int width, int height, juce::TextEditor&)
{
    graphics.setColour(volumetric::theme::accent);
    graphics.drawRect(0, 0, width, height, 1);
}

void VolumetricLookAndFeel::drawButtonBackground(juce::Graphics& graphics, juce::Button& button, const juce::Colour&,
                                                 bool highlighted, bool down)
{
    using namespace volumetric::theme;
    const auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
    if (!button.isEnabled())
    {
        graphics.setColour(background);
        graphics.fillRect(bounds);
        graphics.setColour(faint);
        graphics.drawRect(bounds, 1.0f);
        return;
    }
    if (button.getToggleState())
    {
        graphics.setColour(down ? accentDeep : accent.interpolatedWith(accentDeep, highlighted ? 0.2f : 0.35f));
        graphics.fillRect(bounds);
        graphics.setColour(accent);
        graphics.drawRect(bounds, 1.0f);
        return;
    }
    graphics.setColour(highlighted ? faint : background);
    graphics.fillRect(bounds);
    graphics.setColour(highlighted ? accent.withAlpha(0.7f) : rule);
    graphics.drawRect(bounds, 1.0f);
}

juce::Font VolumetricLookAndFeel::getTextButtonFont(juce::TextButton&, int buttonHeight)
{
    return volumetric::theme::labelFont(std::min(12.0f, static_cast<float>(buttonHeight) * 0.5f));
}

void VolumetricLookAndFeel::drawButtonText(juce::Graphics& graphics, juce::TextButton& button, bool, bool)
{
    using namespace volumetric::theme;
    graphics.setFont(getTextButtonFont(button, button.getHeight()));
    graphics.setColour(!button.isEnabled() ? dim : (button.getToggleState() ? header : text));
    graphics.drawFittedText(button.getButtonText().toUpperCase(), button.getLocalBounds().reduced(4, 0),
                            juce::Justification::centred, 1);
}

juce::Rectangle<int> VolumetricLookAndFeel::getTooltipBounds(const juce::String& tipText, juce::Point<int> screenPos,
                                                             juce::Rectangle<int> parentArea)
{
    juce::TextLayout layout;
    juce::AttributedString string;
    string.append(tipText, juce::Font(juce::FontOptions(13.0f)), volumetric::theme::text);
    string.setWordWrap(juce::AttributedString::byWord);
    layout.createLayout(string, 300.0f);
    const auto width = static_cast<int>(std::ceil(layout.getWidth())) + 20;
    const auto height = static_cast<int>(std::ceil(layout.getHeight())) + 14;
    return juce::Rectangle<int>(screenPos.x > parentArea.getCentreX() ? screenPos.x - (width + 12) : screenPos.x + 18,
                                screenPos.y > parentArea.getCentreY() ? screenPos.y - (height + 6) : screenPos.y + 6,
                                width, height)
        .constrainedWithin(parentArea);
}

void VolumetricLookAndFeel::drawTooltip(juce::Graphics& graphics, const juce::String& tipText, int width, int height)
{
    using namespace volumetric::theme;
    const auto bounds = juce::Rectangle<int>(width, height).toFloat();
    graphics.setColour(header);
    graphics.fillRect(bounds);
    graphics.setColour(accent.withAlpha(0.6f));
    graphics.drawRect(bounds, 1.0f);
    juce::AttributedString string;
    string.append(tipText, juce::Font(juce::FontOptions(13.0f)), text);
    string.setWordWrap(juce::AttributedString::byWord);
    juce::TextLayout layout;
    layout.createLayout(string, static_cast<float>(width) - 20.0f);
    layout.draw(graphics, bounds.reduced(10.0f, 7.0f));
}
