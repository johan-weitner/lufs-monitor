#include "LimiterStrip.h"
#include "Theme.h"

LimiterStrip::LimiterStrip (LufsMonitorProcessor& p) : processor_ (p)
{
    for (auto* b : { &loadButton_, &openButton_, &removeButton_, &autoButton_ })
    {
        b->setColour (juce::TextButton::buttonColourId, theme::control);
        b->setColour (juce::TextButton::textColourOffId, theme::text);
        addAndMakeVisible (b);
    }
    loadButton_.onClick = [this] { showLoadMenu(); };
    openButton_.onClick = [this] { clickOpen(); };
    removeButton_.onClick = [this] { clickRemove(); };
    autoButton_.onClick = [this] { clickAuto(); };

    nameLabel_.setFont (theme::font (17.0f, true));
    nameLabel_.setColour (juce::Label::textColourId, theme::text);
    statusLabel_.setFont (theme::font (14.0f));
    statusLabel_.setColour (juce::Label::textColourId, theme::text);
    rangeLabel_.setFont (theme::font (14.0f));
    rangeLabel_.setColour (juce::Label::textColourId, theme::dimText);
    for (auto* l : { &nameLabel_, &statusLabel_, &rangeLabel_ })
    {
        l->setMinimumHorizontalScale (0.7f);
        l->setBorderSize ({});
        addAndMakeVisible (l);
    }

    controlBox_.setTitle ("Loudness control");
    controlBox_.setColour (juce::ComboBox::backgroundColourId, theme::panel);
    controlBox_.setColour (juce::ComboBox::outlineColourId, theme::panelOutline);
    controlBox_.setColour (juce::ComboBox::textColourId, theme::text);
    controlBox_.setColour (juce::ComboBox::arrowColourId, theme::dimText);
    controlBox_.setTextWhenNothingSelected (juce::String::fromUTF8 ("Choose control\xe2\x80\xa6"));
    controlBox_.onChange = [this]
    {
        const int id = controlBox_.getSelectedId();
        if (id == kLearnItem)
        {
            processor_.setControlId ({});
            processor_.setLearning (true);
        }
        else if (id >= kFirstControl)
        {
            chooseControl (id - kFirstControl);
        }
        refresh();
    };
    addAndMakeVisible (controlBox_);

    rangeSlider_.setTitle ("Search range");
    rangeSlider_.setRange (0.0, 1.0);
    rangeSlider_.setColour (juce::Slider::backgroundColourId, theme::panel);
    rangeSlider_.setColour (juce::Slider::trackColourId, juce::Colour (0xff7cc4ff));
    rangeSlider_.setColour (juce::Slider::thumbColourId, theme::text);
    rangeSlider_.onValueChange = [this]
    {
        processor_.setControlRange ({ (float) rangeSlider_.getMinValue(), (float) rangeSlider_.getMaxValue() });
        refresh();
    };
    addAndMakeVisible (rangeSlider_);

    processor_.beforeSlotChange = [this] { window_.reset(); };
    refresh();
}

LimiterStrip::~LimiterStrip()
{
    processor_.beforeSlotChange = nullptr;
}

//==============================================================================
void LimiterStrip::showLoadMenu()
{
    const auto bundles = lufs::PluginSlot::listBundles();
    juce::PopupMenu menu;
    for (int i = 0; i < bundles.size(); ++i)
        menu.addItem (i + 1, bundles[i].getFileNameWithoutExtension());
    if (bundles.isEmpty())
        menu.addItem (-1, "No VST3 plugins found", false);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (loadButton_),
                        [safe = juce::Component::SafePointer<LimiterStrip> (this), bundles] (int result)
                        { if (safe != nullptr && result > 0) safe->chooseBundle (bundles[result - 1]); });
}

void LimiterStrip::chooseBundle (const juce::File& bundle)
{
    const auto found = processor_.slot().describe (bundle, loadError_);
    if (found.size() == 1)
    {
        loadPlugin (found[0]);
    }
    else if (found.size() > 1)
    {
        juce::PopupMenu menu;
        for (int i = 0; i < found.size(); ++i)
            menu.addItem (i + 1, found[i].name);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (loadButton_),
                            [safe = juce::Component::SafePointer<LimiterStrip> (this), found] (int result)
                            { if (safe != nullptr && result > 0) safe->loadPlugin (found[result - 1]); });
    }
    refresh();
}

void LimiterStrip::loadPlugin (const juce::PluginDescription& description)
{
    processor_.loadHosted (description, loadError_);
    refresh();
}

void LimiterStrip::chooseControl (int index)
{
    loadError_.clear();
    const auto controls = processor_.slot().controls();
    if (juce::isPositiveAndBelow (index, controls.size()))
        processor_.setControlId (lufs::PluginSlot::controlId (*controls[index]));
    refresh();
}

void LimiterStrip::clickAuto()
{
    loadError_.clear();
    auto& autoGain = processor_.autoGain();
    const auto snap = autoGain.snapshot();
    if (snap.state == lufs::AutoState::Capturing && ! snap.hasTransport)
        autoGain.finishCapture();
    else if (snap.isBusy())
        autoGain.cancel();
    else
        processor_.startAuto();
    refresh();
}

void LimiterStrip::clickOpen()
{
    loadError_.clear();
    if (window_ != nullptr)
        window_->toFront (true);
    else if (auto* instance = processor_.slot().instance())
        window_ = std::make_unique<HostedWindow> (*instance, [this] { window_.reset(); });
    refresh();
}

void LimiterStrip::clickRemove()
{
    loadError_.clear();
    processor_.removeHosted();
    refresh();
}

//==============================================================================
void LimiterStrip::rebuildControls()
{
    controlNames_.clear();
    controlBox_.clear (juce::dontSendNotification);
    const auto controls = processor_.slot().controls();
    if (controls.isEmpty())
        return;

    controlBox_.addItem (juce::String::fromUTF8 ("Move a knob to choose\xe2\x80\xa6"), kLearnItem);
    controlBox_.addSeparator();
    for (int i = 0; i < controls.size(); ++i)
    {
        controlNames_.add (controls[i]->getName (64));
        controlBox_.addItem (controlNames_[i], kFirstControl + i);
    }
}

juce::String LimiterStrip::statusText (const lufs::AutoSnapshot& snap) const
{
    if (loadError_.isNotEmpty())
        return loadError_;
    if (processor_.missingPluginName().isNotEmpty())
        return "Could not be loaded. Its settings are kept.";

    auto& slot = processor_.slot();
    if (! slot.isLoaded())
        return "Load a limiter to set the loudness automatically.";
    if (! slot.canRun())
        return slot.name() + " cannot run on this channel";

    const auto* control = slot.findControl (processor_.controlId());
    if (control == nullptr)
        return "Choose a control, or move its knob in the plugin.";
    return lufs::AutoGain::statusText (snap, lufs::PluginSlot::valueText (*control, snap.resultValue));
}

void LimiterStrip::refresh()
{
    auto& slot = processor_.slot();
    const auto snap = processor_.autoGain().snapshot();
    const auto* instance = slot.instance();
    if (instance != shownInstance_)
    {
        shownInstance_ = instance;
        rebuildControls();
    }

    const auto missing = processor_.missingPluginName();
    nameLabel_.setText (missing.isNotEmpty() ? "Missing: " + missing : slot.name(), juce::dontSendNotification);
    statusLabel_.setText (statusText (snap), juce::dontSendNotification);

    const bool loaded = slot.isLoaded();
    const auto id = processor_.controlId();
    const auto* control = slot.findControl (id);

    int selected = 0;
    const auto controls = slot.controls();
    for (int i = 0; i < controls.size() && selected == 0; ++i)
        if (controls[i] == control)
            selected = kFirstControl + i;
    if (controlBox_.getSelectedId() != selected)
        controlBox_.setSelectedId (selected, juce::dontSendNotification);

    const auto range = processor_.controlRange();
    if (! rangeSlider_.isMouseButtonDown())
        rangeSlider_.setMinAndMaxValues (range.getStart(), range.getEnd(), juce::dontSendNotification);
    rangeLabel_.setText (control == nullptr ? juce::String()
                                            : "Search range  " + lufs::PluginSlot::valueText (*control, range.getStart()) + juce::String::fromUTF8 (" \xe2\x80\xa6 ")
                                                  + lufs::PluginSlot::valueText (*control, range.getEnd()),
                         juce::dontSendNotification);

    const bool busy = snap.isBusy();
    const bool finishByHand = snap.state == lufs::AutoState::Capturing && ! snap.hasTransport;
    autoButton_.setButtonText (finishByHand ? "Finish" : busy ? "Cancel" : "Auto");
    autoButton_.setEnabled (busy || (control != nullptr && slot.canRun()));

    openButton_.setVisible (loaded);
    removeButton_.setVisible (loaded || missing.isNotEmpty());
    controlBox_.setVisible (loaded);
    controlBox_.setEnabled (! busy);
    rangeSlider_.setVisible (control != nullptr);
    rangeSlider_.setEnabled (! busy);
    rangeLabel_.setVisible (control != nullptr);
}

void LimiterStrip::paint (juce::Graphics& g)
{
    g.setColour (theme::header.darker (0.15f));
    g.fillRect (getLocalBounds());
    g.setColour (theme::panelOutline);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());
}

void LimiterStrip::resized()
{
    constexpr int kLeft = 24, kRight = 532, kRowHeight = 28, kTop = 13, kBottom = 49;

    loadButton_.setBounds (kLeft, kTop, 104, kRowHeight);
    nameLabel_.setBounds (kLeft + 116, kTop, 212, kRowHeight);
    openButton_.setBounds (360, kTop, 64, kRowHeight);
    removeButton_.setBounds (430, kTop, 78, kRowHeight);
    autoButton_.setBounds (kRight, kTop, 78, kRowHeight);
    statusLabel_.setBounds (kRight + 90, kTop, getWidth() - 24 - (kRight + 90), kRowHeight);

    controlBox_.setBounds (kLeft, kBottom, 240, kRowHeight);
    rangeSlider_.setBounds (kLeft + 252, kBottom, 508 - (kLeft + 252), kRowHeight);
    rangeLabel_.setBounds (kRight, kBottom, getWidth() - 24 - kRight, kRowHeight);
}
