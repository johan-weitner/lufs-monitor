#include "PluginEditor.h"
#include "ui/Theme.h"
#include <cmath>

namespace {
constexpr int kMargin = 24;
constexpr int kHeaderHeight = 56;
constexpr int kTop = LimiterStrip::kHeight;     // everything below the strip is laid out from here
const juce::Rectangle<int> kStatusArea  { 150, kTop + 180, 220, 28 };
const juce::Rectangle<int> kFooterArea  { 0, kTop + 604, LufsMonitorEditor::kWidth, 30 };
}

/** Dark rotary knob with a value arc, in the style of the mockups. */
class LufsMonitorEditor::KnobLook final : public juce::LookAndFeel_V4
{
public:
    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float position,
                           float startAngle, float endAngle, juce::Slider&) override
    {
        const auto area = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (6.0f);
        const float radius = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f;
        const auto centre = area.getCentre();
        const float angle = startAngle + position * (endAngle - startAngle);

        juce::Path track, value;
        track.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, startAngle, endAngle, true);
        value.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, startAngle, angle, true);
        g.setColour (theme::control);
        g.strokePath (track, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (juce::Colour (0xff7cc4ff));
        g.strokePath (value, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const float knobRadius = radius - 9.0f;
        const auto knob = juce::Rectangle<float> (knobRadius * 2.0f, knobRadius * 2.0f).withCentre (centre);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff5a616c), centre.x, knob.getY(),
                                                 juce::Colour (0xff2a2e35), centre.x, knob.getBottom(), false));
        g.fillEllipse (knob);
        g.setColour (juce::Colour (0xff14161a));
        g.drawEllipse (knob, 1.5f);

        const juce::Point<float> tip (centre.x + (knobRadius - 6.0f) * std::sin (angle), centre.y - (knobRadius - 6.0f) * std::cos (angle));
        const juce::Point<float> base (centre.x + knobRadius * 0.45f * std::sin (angle), centre.y - knobRadius * 0.45f * std::cos (angle));
        g.setColour (theme::text);
        g.drawLine (juce::Line<float> (base, tip), 3.0f);
    }
};

LufsMonitorEditor::LufsMonitorEditor (LufsMonitorProcessor& p)
    : AudioProcessorEditor (p), processor_ (p), knobLook_ (std::make_unique<KnobLook>()), historyGraph_ (p), limiterStrip_ (p)
{
    targetKnob_.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    targetKnob_.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    targetKnob_.setLookAndFeel (knobLook_.get());
    targetKnob_.setTitle ("Target LUFS-I");
    addAndMakeVisible (targetKnob_);
    targetAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor_.apvts, LufsMonitorProcessor::kTargetId, targetKnob_);

    targetField_.setEditable (true);
    targetField_.setJustificationType (juce::Justification::centred);
    targetField_.setFont (theme::font (26.0f, true));
    targetField_.setColour (juce::Label::backgroundColourId, theme::panel);
    targetField_.setColour (juce::Label::outlineColourId, theme::panelOutline);
    targetField_.setColour (juce::Label::textColourId, theme::text);
    targetField_.setColour (juce::Label::backgroundWhenEditingColourId, theme::panel);
    targetField_.setColour (juce::Label::textWhenEditingColourId, theme::text);
    targetField_.setTitle ("Target LUFS-I");
    targetField_.onTextChange = [this] { commitTargetText(); };
    addAndMakeVisible (targetField_);

    for (auto* button : { &minusButton_, &plusButton_, &resetButton_ })
    {
        button->setColour (juce::TextButton::buttonColourId, theme::control);
        button->setColour (juce::TextButton::textColourOffId, theme::text);
        addAndMakeVisible (button);
    }
    minusButton_.setTitle ("Lower target by 0.1");
    plusButton_.setTitle ("Raise target by 0.1");
    minusButton_.onClick = [this] { nudgeTarget (-0.1f); };
    plusButton_.onClick  = [this] { nudgeTarget (0.1f); };
    resetButton_.onClick = [this] { processor_.requestReset(); };

    addAndMakeVisible (readout_);
    addAndMakeVisible (arcMeter_);
    addAndMakeVisible (historyGraph_);
    addAndMakeVisible (limiterStrip_);

    setResizable (false, false);
    setSize (kWidth, kHeight);
    refresh();
    startTimerHz (30);
}

LufsMonitorEditor::~LufsMonitorEditor()
{
    stopTimer();
    targetAttachment_.reset();
    targetKnob_.setLookAndFeel (nullptr);
}

void LufsMonitorEditor::resized()
{
    resetButton_.setBounds (kWidth - kMargin - 86, 14, 86, 28);

    limiterStrip_.setBounds (0, kHeaderHeight, kWidth, LimiterStrip::kHeight);

    targetKnob_.setBounds (kMargin, kTop + 96, 116, 116);
    targetField_.setBounds (150, kTop + 122, 176, 46);
    plusButton_.setBounds (332, kTop + 122, 38, 22);
    minusButton_.setBounds (332, kTop + 146, 38, 22);

    readout_.setBounds (kWidth - kMargin - 360, kTop + 72, 360, 150);
    arcMeter_.setBounds (kMargin, kTop + 236, kWidth - 2 * kMargin, 214);
    historyGraph_.setBounds (kMargin, kTop + 484, kWidth - 2 * kMargin, 112);
}

void LufsMonitorEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    g.setColour (theme::header);
    g.fillRect (0, 0, kWidth, kHeaderHeight);
    g.setColour (theme::panelOutline);
    g.drawHorizontalLine (kHeaderHeight, 0.0f, static_cast<float> (kWidth));

    g.setColour (theme::text);
    g.setFont (theme::font (22.0f, true));
    g.drawText ("LUFS MONITOR", kMargin, 0, 400, kHeaderHeight, juce::Justification::centredLeft);

    g.setColour (theme::dimText);
    g.setFont (theme::font (13.0f, true));
    g.drawText ("TARGET LUFS-I", 150, kTop + 98, 220, 18, juce::Justification::centredLeft);
    g.drawText ("LUFS-I OVER TIME", kMargin, kTop + 460, 300, 18, juce::Justification::centredLeft);

    // Status light.
    const auto statusColour = shownMeasuring_ ? theme::toColour (lufs::kGreen) : theme::toColour (lufs::kGrey);
    g.setColour (statusColour);
    g.fillEllipse (static_cast<float> (kStatusArea.getX()), static_cast<float> (kStatusArea.getCentreY()) - 5.0f, 10.0f, 10.0f);
    g.setColour (shownMeasuring_ ? theme::text : theme::dimText);
    g.drawText (shownMeasuring_ ? "MEASURING" : "PAUSED", kStatusArea.withTrimmedLeft (18), juce::Justification::centredLeft);

    g.setColour (theme::dimText);
    g.setFont (theme::font (14.0f, true));
    g.drawText ("INTEGRATED TIME  " + formatTime (shownSeconds_), kFooterArea, juce::Justification::centred);
}

void LufsMonitorEditor::refresh()
{
    // A reset is applied by the audio thread; until it runs, show the cleared state.
    const bool resetPending = processor_.isResetPending();
    const float target = processor_.targetLufs();
    float lufs = resetPending ? std::numeric_limits<float>::quiet_NaN() : processor_.integratedLufs();
    const float seconds = resetPending ? 0.0f : processor_.measuredSeconds();

    // While Auto searches, show what its tries measure instead of the live reading.
    limiterStrip_.refresh();
    if (const auto snap = processor_.autoGain().snapshot(); snap.state == lufs::AutoState::Searching && ! std::isnan (snap.lastTryLufs))
        lufs = snap.lastTryLufs;

    // If the host has stopped calling us (bypass, suspended processing), we are not measuring.
    const auto blockCounter = processor_.blockCounter();
    if (blockCounter != lastBlockCounter_)
    {
        lastBlockCounter_ = blockCounter;
        ticksSinceBlock_ = 0;
    }
    else if (ticksSinceBlock_ < kStaleTicks)
    {
        ++ticksSinceBlock_;
    }
    const bool measuring = processor_.isMeasuring() && ticksSinceBlock_ < kStaleTicks;

    if (firstRefresh_ || ! juce::exactlyEqual (target, shownTarget_))
    {
        shownTarget_ = target;
        if (! targetField_.isBeingEdited())
            targetField_.setText (juce::String (target, 1) + " LUFS", juce::dontSendNotification);
    }

    shownLufs_ = lufs;
    const float delta = lufs - target;                  // NaN while there is no reading
    readout_.setValues (lufs, delta);
    arcMeter_.setDelta (delta);
    historyGraph_.setCleared (resetPending);
    historyGraph_.refresh();

    if (firstRefresh_ || measuring != shownMeasuring_)
    {
        shownMeasuring_ = measuring;
        repaint (kStatusArea);
    }
    if (firstRefresh_ || static_cast<int> (seconds) != static_cast<int> (shownSeconds_))
    {
        shownSeconds_ = seconds;
        repaint (kFooterArea);
    }
    firstRefresh_ = false;
}

juce::String LufsMonitorEditor::shownReadingText() const
{
    return formatLufs (shownLufs_);
}

void LufsMonitorEditor::nudgeTarget (float deltaLufs)
{
    if (auto* param = processor_.apvts.getParameter (LufsMonitorProcessor::kTargetId))
    {
        const float current = param->convertFrom0to1 (param->getValue());
        const float next = std::round ((current + deltaLufs) * 10.0f) / 10.0f;
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->convertTo0to1 (next));   // clamps to the range
        param->endChangeGesture();
    }
}

void LufsMonitorEditor::commitTargetText()
{
    if (auto* param = processor_.apvts.getParameter (LufsMonitorProcessor::kTargetId))
    {
        if (const auto value = parseTargetText (targetField_.getText()))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->convertTo0to1 (*value));
            param->endChangeGesture();
        }
        // Whether accepted or rejected, show the target as it now stands.
        shownTarget_ = processor_.targetLufs();
        targetField_.setText (juce::String (shownTarget_, 1) + " LUFS", juce::dontSendNotification);
    }
}

std::optional<float> parseTargetText (const juce::String& text)
{
    auto s = text.replace (juce::String::fromUTF8 ("\xe2\x88\x92"), "-")     // Unicode minus
                 .replace (juce::String::fromUTF8 ("\xe2\x80\x93"), "-")     // en dash
                 .replace (juce::String::fromUTF8 ("\xe2\x80\x94"), "-")     // em dash
                 .replaceCharacter (',', '.')
                 .trim();
    if (s.endsWithIgnoreCase ("LUFS"))
        s = s.dropLastCharacters (4).trim();

    // Optional sign, digits, at most one decimal point, at least one digit, nothing else.
    const auto body = s.startsWithChar ('-') || s.startsWithChar ('+') ? s.substring (1) : s;
    if (body.isEmpty() || ! body.containsOnly ("0123456789.") || ! body.containsAnyOf ("0123456789")
        || body.indexOfChar ('.') != body.lastIndexOfChar ('.'))
        return std::nullopt;

    const float typed = s.getFloatValue();
    const float value = typed > 0.0f ? -typed : typed;    // a target is always negative
    return juce::jlimit (-30.0f, -6.0f, value);
}
