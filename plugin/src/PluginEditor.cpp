#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

#include "FactoryPresets.h"
#include "ParameterLayout.h"
#include "PluginProcessor.h"
#include "ui/MeshValueFormat.h"
#include "ui/RotaryKnob.h"

using namespace mesh::ui;

namespace {

constexpr int closedWidth() {
    return mesh::ui::baseWidth;
}
constexpr int kTopBarHeight = mesh::ui::topBarHeight;
constexpr float kKnobCellHeight = 100.0f;

juce::Label& styleLabel(juce::Label& label, float size, juce::Colour colourValue,
                        juce::Justification justification = juce::Justification::centredLeft) {
    label.setFont(monoFont(size));
    label.setColour(juce::Label::textColourId, colourValue);
    label.setJustificationType(justification);
    return label;
}

juce::String formatTimeChoice(float value) {
    return kTimeModes[clampTimeMode(value)].id;
}

} // namespace

class MeshAudioProcessorEditor::Content final : public juce::Component {
public:
    std::function<void()> onResized;
    std::function<void()> onTopBarContextMenu;
    void paint(juce::Graphics& g) override {
        // 1 px vertical top-bar divider between MESH wordmark and VAR-MU LEVELER submark.
        g.setColour(colour(borderControl));
        g.fillRect(101.0f, 14.0f, 1.0f, 18.0f);
    }
    void resized() override {
        if (onResized) {
            onResized();
        }
    }
    void mouseDown(const juce::MouseEvent& event) override {
        if (event.mods.isPopupMenu() && (event.y < kTopBarHeight) && onTopBarContextMenu) {
            onTopBarContextMenu();
        }
    }
};

class MeshAudioProcessorEditor::LogoMark final : public juce::Component {
public:
    void paint(juce::Graphics& g) override {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour(colour(bgControl));
        g.fillRoundedRectangle(bounds, 4.0f);
        g.setColour(colour(borderLogo));
        g.drawRoundedRectangle(bounds.reduced(0.5f), 4.0f, 1.0f);

        juce::Path mark;
        const float left = bounds.getX() + 4.5f;
        const float right = bounds.getRight() - 4.5f;
        const float top = bounds.getY() + 4.5f;
        const float bottom = bounds.getBottom() - 4.5f;
        const float middle = bounds.getCentreX();
        mark.startNewSubPath(left, bottom);
        mark.lineTo(left, top);
        mark.lineTo(middle, (top + bottom) * 0.48f);
        mark.lineTo(right, top);
        mark.lineTo(right, bottom);
        g.setColour(colour(accentBrass));
        g.strokePath(mark, juce::PathStrokeType(1.8f, juce::PathStrokeType::curved,
                                                juce::PathStrokeType::rounded));
        g.setColour(colour(accentOxideText));
        g.fillEllipse(middle - 1.35f, bottom - 2.35f, 2.7f, 2.7f);
    }
};

class MeshAudioProcessorEditor::LevelMatchButton final : public juce::Component {
public:
    std::function<void()> onClick;

    void setState(bool measuring, float progress, const juce::String& flash) {
        if ((measuring == measuring_) && (std::abs(progress - progress_) < 0.001f) &&
            (flash == flash_)) {
            return;
        }
        measuring_ = measuring;
        progress_ = progress;
        flash_ = flash;
        repaint();
    }

    void paint(juce::Graphics& g) override {
        const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(colour(bgControl));
        g.fillRoundedRectangle(bounds, 4.0f);

        if (measuring_ && (progress_ > 0.0f)) {
            g.setColour(colour(accentBrassFill));
            g.fillRoundedRectangle(bounds.withWidth(bounds.getWidth() * progress_), 4.0f);
        }

        g.setColour(measuring_ ? colour(accentBrass) : colour(borderControlHover));
        g.drawRoundedRectangle(bounds, 4.0f, 1.0f);
        g.setFont(monoFont(10.5f, true));
        g.setColour(measuring_ ? colour(accentBrassText) : colour(inkPrimary));
        const auto text = measuring_ ? juce::String("MEASURING LUFS...")
                                     : (flash_.isNotEmpty() ? flash_ : juce::String("LEVEL-MATCH"));
        g.drawText(text, getLocalBounds(), juce::Justification::centred, false);
    }

    void mouseDown(const juce::MouseEvent&) override {
        if (onClick) {
            onClick();
        }
    }

private:
    bool measuring_ = false;
    float progress_ = 0.0f;
    juce::String flash_;
};

class MeshAudioProcessorEditor::ChannelBank final : public juce::Component {
public:
    ChannelBank(MeshAudioProcessor& processor, int channel)
        : processor_(processor), channel_(channel) {
        title_.setFont(sansFont(11.0f, true));
        title_.setColour(juce::Label::textColourId, colour(inkPrimary));
        addAndMakeVisible(title_);

        timeTag_.setFont(monoFont(10.0f));
        timeTag_.setColour(juce::Label::textColourId, colour(inkSecondary));
        timeTag_.setJustificationType(juce::Justification::centredRight);
        addAndMakeVisible(timeTag_);

        input_ = std::make_unique<RotaryKnob>(
            processor_, KnobStyle{mesh_ids::chInput[channel_], "Input", 48.0f, 9, true, 1.0f, false,
                                  false, [](float value) { return formatSignedDb(value); }});
        threshold_ = std::make_unique<RotaryKnob>(
            processor_,
            KnobStyle{mesh_ids::chThreshold[channel_], "Threshold", 52.0f, 11, false, 0.0f, false,
                      true, [](float value) { return formatUnitless(value); }});
        bias_ = std::make_unique<RotaryKnob>(
            processor_, KnobStyle{mesh_ids::chBias[channel_], "Bias", 48.0f, 11, false, 0.0f, false,
                                  false, [](float value) { return formatUnitless(value); }});
        time_ = std::make_unique<RotaryKnob>(
            processor_, KnobStyle{mesh_ids::chTime[channel_], "Time", 48.0f, 10, false, 1.0f, false,
                                  false, [](float value) { return formatTimeChoice(value); }});
        output_ = std::make_unique<RotaryKnob>(
            processor_, KnobStyle{mesh_ids::chOutput[channel_], "Output", 48.0f, 9, true, 0.0f,
                                  false, false, [](float value) { return formatSignedDb(value); }});
        for (auto* knob :
             {input_.get(), threshold_.get(), bias_.get(), time_.get(), output_.get()}) {
            addAndMakeVisible(knob);
        }

        const auto styleSlider = [](juce::Slider& slider) {
            slider.setSliderStyle(juce::Slider::LinearHorizontal);
            slider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
            slider.setRange(0.0, 1.0, 0.005);
        };
        styleSlider(attack_);
        styleSlider(release_);
        const auto bindGangedSlider = [this](juce::Slider& slider, const char* paramId,
                                             std::unique_ptr<juce::ParameterAttachment>& attach,
                                             bool& updatingFlag) {
            if (auto* param = dynamic_cast<juce::RangedAudioParameter*>(
                    processor_.valueTreeState().getParameter(paramId))) {
                attach = std::make_unique<juce::ParameterAttachment>(
                    *param,
                    [&slider, &updatingFlag, this](float value) {
                        updatingFlag = true;
                        slider.setValue(static_cast<double>(value), juce::dontSendNotification);
                        updatingFlag = false;
                        refreshLabels();
                    },
                    &processor_.undoManager());
                attach->sendInitialUpdate();
            }
            slider.onDragStart = [this, paramId] { processor_.beginParameterGesture(paramId); };
            slider.onValueChange = [this, &slider, paramId, &updatingFlag] {
                if (!updatingFlag) {
                    processor_.setGangedParameterValue(paramId,
                                                       static_cast<float>(slider.getValue()));
                }
                refreshLabels();
            };
            slider.onDragEnd = [this, paramId] { processor_.endParameterGesture(paramId); };
        };
        bindGangedSlider(attack_, mesh_ids::chAttack[channel_], attackAttachment_, updatingAttack_);
        bindGangedSlider(release_, mesh_ids::chRelease[channel_], releaseAttachment_,
                         updatingRelease_);
        addAndMakeVisible(attack_);
        addAndMakeVisible(release_);

        styleLabel(attackName_, 9.5f, colour(inkSecondary));
        styleLabel(attackValue_, 9.5f, colour(accentBrassText), juce::Justification::centredRight);
        styleLabel(releaseName_, 9.5f, colour(inkSecondary));
        styleLabel(releaseValue_, 9.5f, colour(accentBrassText), juce::Justification::centredRight);
        addAndMakeVisible(attackName_);
        addAndMakeVisible(attackValue_);
        addAndMakeVisible(releaseName_);
        addAndMakeVisible(releaseValue_);

        styleLabel(summary_, 9.5f, colour(inkMuted), juce::Justification::centred);
        addAndMakeVisible(summary_);

        refresh();
    }

    void setSecondaryMono(bool mono) {
        mono_ = mono;
        monoLabel_ = mono;
        setEnabled(!mono);
        setAlpha(mono ? 0.38f : 1.0f);
        setInterceptsMouseClicks(!mono, !mono);
        refresh();
    }

    void setMono(bool mono) {
        monoLabel_ = mono;
        refresh();
    }

    void refresh() {
        const int timeIndex = clampTimeMode(rawValue(mesh_ids::chTime[channel_]));
        const auto& mode = kTimeModes[timeIndex];
        if ((timeIndex != lastTimeIndex_) || (mono_ != lastMono_)) {
            lastTimeIndex_ = timeIndex;
            lastMono_ = mono_;
            const bool variable = mode.variable;
            attack_.setVisible(variable);
            release_.setVisible(variable);
            attackName_.setVisible(variable);
            attackValue_.setVisible(variable);
            releaseName_.setVisible(variable);
            releaseValue_.setVisible(variable);
            summary_.setVisible(!variable);
            if (!variable) {
                const auto b = timeModeBallistics(timeIndex, 0.5f, 0.5f);
                const juce::String kind =
                    mode.programDependent ? "Dual-cap Program-Dependent" : "Fixed";
                const juce::String behaviour = mode.programDependent ? "" : "  single-RC";
                summary_.setText(kind + " " + juce::String(b.attackMs, 1) + " ms / " +
                                     formatFixedRelease(b.releaseMs) + behaviour,
                                 juce::dontSendNotification);
            }
            repaint();
        }

        const int topology = static_cast<int>(std::lround(rawValue(mesh_ids::topology)));
        if ((topology != lastTopology_) || (monoLabel_ != lastTopoMono_)) {
            lastTopology_ = topology;
            lastTopoMono_ = monoLabel_;
            if (monoLabel_ && (channel_ == 0)) {
                title_.setText("CH 1" + dotSeparator() + "MONO", juce::dontSendNotification);
            } else if (channel_ == 0) {
                title_.setText(topology == 1 ? "CH 1" + dotSeparator() + "MID"
                                             : "CH 1" + dotSeparator() + "L",
                               juce::dontSendNotification);
            } else {
                title_.setText(topology == 1 ? "CH 2" + dotSeparator() + "SIDE"
                                             : "CH 2" + dotSeparator() + "R",
                               juce::dontSendNotification);
            }
        }

        refreshLabels();
        const bool gangOn = rawValue(mesh_ids::controlGang) >= 0.5f;
        if ((channel_ == 1) && (gangOn != lastGang_)) {
            lastGang_ = gangOn;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(colour(bgRow1));
        if ((channel_ == 1) && (rawValue(mesh_ids::controlGang) >= 0.5f)) {
            g.setColour(colour(bgGangedTint));
            g.fillRect(getLocalBounds());
        }
        g.setColour(colour(accentBrass));
        g.fillEllipse(16.0f, 13.0f, 6.0f, 6.0f);
        g.setColour(colour(borderHairline));
        g.drawLine(16.0f, 30.0f, static_cast<float>(getWidth()) - 16.0f, 30.0f, 1.0f);
    }

    void resized() override {
        auto area = getLocalBounds().reduced(16, 0);
        title_.setBounds(area.getX() + 12, 6, area.getWidth() - 170, 18);
        timeTag_.setBounds(area.getRight() - 158, 6, 158, 18);

        auto grid = area.withTrimmedTop(34).removeFromTop(static_cast<int>(kKnobCellHeight));
        const int cellWidth = grid.getWidth() / 5;
        auto placeKnob = [&](RotaryKnob& knob, int index) {
            knob.setBounds(grid.getX() + cellWidth * index, grid.getY(), cellWidth,
                           static_cast<int>(kKnobCellHeight));
        };
        placeKnob(*input_, 0);
        placeKnob(*threshold_, 1);
        placeKnob(*bias_, 2);
        placeKnob(*time_, 3);
        placeKnob(*output_, 4);

        auto strip =
            area.withTrimmedTop(34 + static_cast<int>(kKnobCellHeight) + 4).removeFromTop(48);
        summary_.setBounds(strip);
        auto varArea = strip;
        auto attackArea = varArea.removeFromLeft(varArea.getWidth() / 2).reduced(4, 0);
        varArea.removeFromLeft(8);
        auto releaseArea = varArea.reduced(4, 0);
        const auto placeSlider = [](juce::Slider& slider, juce::Label& name, juce::Label& value,
                                    juce::Rectangle<int> bounds) {
            name.setBounds(bounds.removeFromTop(13));
            value.setBounds(bounds.removeFromTop(13));
            slider.setBounds(bounds.removeFromTop(16));
        };
        placeSlider(attack_, attackName_, attackValue_, attackArea);
        placeSlider(release_, releaseName_, releaseValue_, releaseArea);
    }

private:
    float rawValue(const char* id) const {
        if (const auto* value = processor_.valueTreeState().getRawParameterValue(id)) {
            return value->load();
        }
        return 0.0f;
    }

    void refreshLabels() {
        const int timeIndex = clampTimeMode(rawValue(mesh_ids::chTime[channel_]));
        const float attackVal = static_cast<float>(attack_.getValue());
        const float releaseVal = static_cast<float>(release_.getValue());
        if ((timeIndex == lastLabelTimeIndex_) && (attackVal == lastLabelAttack_) &&
            (releaseVal == lastLabelRelease_)) {
            return;
        }
        lastLabelTimeIndex_ = timeIndex;
        lastLabelAttack_ = attackVal;
        lastLabelRelease_ = releaseVal;
        if (kTimeModes[timeIndex].variable) {
            attackName_.setText(juce::String("ATTACK (") + kTimeModes[timeIndex].id + ")",
                                juce::dontSendNotification);
            releaseName_.setText(juce::String("RELEASE (") + kTimeModes[timeIndex].id + ")",
                                 juce::dontSendNotification);
            attackValue_.setText(formatAttackMs(timeIndex, attackVal), juce::dontSendNotification);
            releaseValue_.setText(formatReleaseMs(timeIndex, releaseVal),
                                  juce::dontSendNotification);
        }
        timeTag_.setText(formatTimeSummary(timeIndex, attackVal, releaseVal),
                         juce::dontSendNotification);
    }

    MeshAudioProcessor& processor_;
    int channel_ = 0;
    juce::Label title_;
    juce::Label timeTag_;
    std::unique_ptr<RotaryKnob> input_;
    std::unique_ptr<RotaryKnob> threshold_;
    std::unique_ptr<RotaryKnob> bias_;
    std::unique_ptr<RotaryKnob> time_;
    std::unique_ptr<RotaryKnob> output_;
    juce::Slider attack_;
    juce::Slider release_;
    bool updatingAttack_ = false;
    bool updatingRelease_ = false;
    std::unique_ptr<juce::ParameterAttachment> attackAttachment_;
    std::unique_ptr<juce::ParameterAttachment> releaseAttachment_;
    juce::Label attackName_;
    juce::Label attackValue_;
    juce::Label releaseName_;
    juce::Label releaseValue_;
    juce::Label summary_;
    int lastTimeIndex_ = -1;
    int lastTopology_ = -1;
    int lastLabelTimeIndex_ = -1;
    float lastLabelAttack_ = -1.0f;
    float lastLabelRelease_ = -1.0f;
    bool lastGang_ = false;
    bool lastMono_ = false;
    bool lastTopoMono_ = false;
    bool mono_ = false;
    bool monoLabel_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChannelBank)
};

MeshAudioProcessorEditor::MeshAudioProcessorEditor(MeshAudioProcessor& processor)
    : juce::AudioProcessorEditor(&processor), processor_(processor),
      drawer_(processor, lookAndFeel_) {
    setLookAndFeel(&lookAndFeel_);
    setOpaque(true);

    content_ = std::make_unique<Content>();
    content_->onResized = [this] { layoutContent(); };
    content_->onTopBarContextMenu = [this] { showScaleMenu(); };
    addAndMakeVisible(*content_);

    logo_ = std::make_unique<LogoMark>();
    content_->addAndMakeVisible(*logo_);

    wordmark_.setText("MESH", juce::dontSendNotification);
    wordmark_.setFont(sansFont(14.0f, true));
    wordmark_.setColour(juce::Label::textColourId, colour(inkBright));
    content_->addAndMakeVisible(wordmark_);

    submark_.setText("VAR-MU LEVELER", juce::dontSendNotification);
    submark_.setFont(monoFont(9.5f));
    submark_.setColour(juce::Label::textColourId, colour(inkMuted));
    content_->addAndMakeVisible(submark_);

    styleLabel(sidechainHeader_, 9.5f, colour(inkMuted));
    sidechainHeader_.setText("SIDECHAIN CONDITIONING", juce::dontSendNotification);
    styleLabel(sidechainStatus_, 9.5f, colour(inkMuted), juce::Justification::centredRight);
    sidechainStatus_.setText("INTERNAL", juce::dontSendNotification);
    styleLabel(colorHeader_, 9.5f, colour(inkMuted));
    colorHeader_.setText("STAGE COLOR", juce::dontSendNotification);
    styleLabel(colorBadge_, 9.5f, colour(accentBrass), juce::Justification::centredRight);
    colorBadge_.setText("6386", juce::dontSendNotification);
    styleLabel(parallelHeader_, 9.5f, colour(inkMuted));
    parallelHeader_.setText("PARALLEL & LOUDNESS", juce::dontSendNotification);
    styleLabel(parallelStatus_, 9.5f, colour(inkMuted), juce::Justification::centredRight);
    parallelStatus_.setText("PHASE-SAFE DRY-OS", juce::dontSendNotification);
    content_->addAndMakeVisible(sidechainHeader_);
    content_->addAndMakeVisible(sidechainStatus_);
    content_->addAndMakeVisible(colorHeader_);
    content_->addAndMakeVisible(colorBadge_);
    content_->addAndMakeVisible(parallelHeader_);
    content_->addAndMakeVisible(parallelStatus_);

    presetPrev_.onClick = [this] { selectPreset(presetIndex_ - 1); };
    presetNext_.onClick = [this] { selectPreset(presetIndex_ + 1); };
    presetPrev_.setButtonText(juce::String::fromUTF8("\xE2\x80\xB9"));
    presetNext_.setButtonText(juce::String::fromUTF8("\xE2\x80\xBA"));
    abCopy_.setButtonText(juce::String::fromUTF8("\xE2\x86\x92"));
    undo_.setButtonText(juce::String::fromUTF8("\xE2\x86\xB6"));
    redo_.setButtonText(juce::String::fromUTF8("\xE2\x86\xB7"));
    presetBox_.addItemList(mesh::presets::names(), 1);
    presetBox_.setSelectedItemIndex(0, juce::dontSendNotification);
    presetBox_.onChange = [this] { selectPreset(presetBox_.getSelectedItemIndex()); };
    content_->addAndMakeVisible(presetPrev_);
    content_->addAndMakeVisible(presetNext_);
    content_->addAndMakeVisible(presetBox_);

    abA_.setClickingTogglesState(false);
    abB_.setClickingTogglesState(false);
    abCopy_.setClickingTogglesState(false);
    undo_.setClickingTogglesState(false);
    redo_.setClickingTogglesState(false);
    abA_.onClick = [this] {
        if (processor_.isSlotBActive()) {
            processor_.toggleAB();
        }
        refreshTransportButtons();
    };
    abB_.onClick = [this] {
        if (!processor_.isSlotBActive()) {
            processor_.toggleAB();
        }
        refreshTransportButtons();
    };
    abCopy_.onClick = [this] { processor_.copyAtoB(); };
    undo_.onClick = [this] {
        processor_.undoManager().undo();
        refreshTransportButtons();
    };
    redo_.onClick = [this] {
        processor_.undoManager().redo();
        refreshTransportButtons();
    };
    content_->addAndMakeVisible(abA_);
    content_->addAndMakeVisible(abB_);
    content_->addAndMakeVisible(abCopy_);
    content_->addAndMakeVisible(undo_);
    content_->addAndMakeVisible(redo_);

    delta_ = std::make_unique<TogglePill>(
        processor_, mesh_ids::delta, "", juce::String::fromUTF8("\xCE\x94 DELTA"),
        juce::String::fromUTF8("\xCE\x94 DELTA"), PillStyle::oxide, false);
    bypass_ = std::make_unique<TogglePill>(processor_, mesh_ids::bypass, "", "BYPASS", "BYPASS",
                                           PillStyle::bypass, false);
    content_->addAndMakeVisible(*delta_);
    content_->addAndMakeVisible(*bypass_);

    setupButton_.setClickingTogglesState(false);
    setupButton_.onClick = [this] { setDrawerOpen(!drawerOpen_); };
    content_->addAndMakeVisible(setupButton_);

    telemetry_.setBounds(0, 0, 0, 0);
    content_->addAndMakeVisible(telemetry_);

    ch1Bank_ = std::make_unique<ChannelBank>(processor_, 0);
    ch2Bank_ = std::make_unique<ChannelBank>(processor_, 1);
    content_->addAndMakeVisible(*ch1Bank_);
    content_->addAndMakeVisible(*ch2Bank_);

    gang_ = std::make_unique<TogglePill>(processor_, mesh_ids::controlGang, "", "SPLIT", "GANG ON",
                                         PillStyle::gang, false);
    topology_ = std::make_unique<SegmentedControl>(processor_, mesh_ids::topology,
                                                   juce::StringArray{"L/R", "M/S"}, false);
    linkKnob_ = std::make_unique<RotaryKnob>(
        processor_, KnobStyle{mesh_ids::detectorLink, "Det Link", 42.0f, 9, false, 0.0f, false,
                              false, [](float value) { return formatPercent(value); }});
    content_->addAndMakeVisible(*gang_);
    content_->addAndMakeVisible(*topology_);
    content_->addAndMakeVisible(*linkKnob_);

    monoLayout_ = (processor_.getBus(false, 0) != nullptr) &&
                  (processor_.getBus(false, 0)->getNumberOfChannels() == 1);
    telemetry_.setRouting(static_cast<int>(std::lround(rawValue(mesh_ids::topology))), monoLayout_);
    ch1Bank_->setMono(monoLayout_);
    ch2Bank_->setSecondaryMono(monoLayout_);
    if (monoLayout_) {
        gang_->setEnabled(false);
        gang_->setAlpha(0.38f);
        topology_->setEnabled(false);
        topology_->setAlpha(0.38f);
        linkKnob_->setEnabled(false);
        linkKnob_->setAlpha(0.38f);
    }

    content_->addAndMakeVisible(sidechainPlot_);
    hpfKnob_ = std::make_unique<RotaryKnob>(
        processor_, KnobStyle{mesh_ids::sidechainHpf, "SC HPF", 40.0f, 9, false, 0.0f, true, false,
                              [](float value) { return formatHpf(value); }});
    tiltKnob_ = std::make_unique<RotaryKnob>(
        processor_, KnobStyle{mesh_ids::sidechainTilt, "SC Tilt", 40.0f, 9, true, 0.0f, false,
                              false, [](float value) { return formatSignedDb(value); }});
    content_->addAndMakeVisible(*hpfKnob_);
    content_->addAndMakeVisible(*tiltKnob_);
    tap_ = std::make_unique<SegmentedControl>(processor_, mesh_ids::tap,
                                              juce::StringArray{"FB", "FF"}, false);
    source_ = std::make_unique<SegmentedControl>(processor_, mesh_ids::source,
                                                 juce::StringArray{"INT", "EXT"}, false);
    listen_ = std::make_unique<TogglePill>(processor_, mesh_ids::listen, "", "SC LISTEN",
                                           "SC LISTEN", PillStyle::brass, false);
    content_->addAndMakeVisible(*tap_);
    content_->addAndMakeVisible(*source_);
    content_->addAndMakeVisible(*listen_);

    thdKnob_ = std::make_unique<RotaryKnob>(
        processor_, KnobStyle{mesh_ids::thdColor, "THD / Color", 48.0f, 11, false, 0.0f, false,
                              false, [](float value) { return formatPercent(value); }});
    content_->addAndMakeVisible(*thdKnob_);

    mixKnob_ = std::make_unique<RotaryKnob>(
        processor_, KnobStyle{mesh_ids::mix, "Mix", 46.0f, 11, false, 0.0f, false, false,
                              [](float value) { return formatPercent(value); }});
    autoGain_ = std::make_unique<TogglePill>(processor_, mesh_ids::autoGain, "AUTO GAIN", "OFF",
                                             "ON", PillStyle::brass, true);
    levelMatch_ = std::make_unique<LevelMatchButton>();
    levelMatch_->onClick = [this] {
        if (processor_.isLevelMatchMeasuring()) {
            processor_.cancelLevelMatch();
            wasMeasuring_ = false;
        } else {
            levelMatchApplyCountBefore_ = processor_.levelMatchApplyCount();
            processor_.triggerLevelMatch();
            levelMatchStartedMs_ = juce::Time::getMillisecondCounter();
            wasMeasuring_ = true;
        }
    };
    content_->addAndMakeVisible(*mixKnob_);
    content_->addAndMakeVisible(*autoGain_);
    content_->addAndMakeVisible(*levelMatch_);

    content_->addAndMakeVisible(drawer_);
    drawer_.setVisible(false);
    drawer_.setLatencyText("0 smp (0.00 ms)");

    logicalHeight_ = closedHeight;
    content_->setSize(closedWidth(), closedHeight);
    setResizable(true, true);
    setResizeLimits(765, 423, 2040, 1128);
    if (auto* boundsConstrainer = getConstrainer()) {
        boundsConstrainer->setFixedAspectRatio(static_cast<double>(closedWidth()) / closedHeight);
    }
    setSize(closedWidth(), closedHeight);
    resized();

    startTimerHz(60);
}

MeshAudioProcessorEditor::~MeshAudioProcessorEditor() {
    stopTimer();
    setLookAndFeel(nullptr);
}

void MeshAudioProcessorEditor::paint(juce::Graphics& g) {
    g.fillAll(colour(bgChassis));
    const float scale = scale_;
    const float width = static_cast<float>(getWidth());
    g.setColour(colour(bgTopBar));
    g.fillRect(0.0f, 0.0f, width, static_cast<float>(kTopBarHeight) * scale);
    g.setColour(colour(bgTelemetry));
    g.fillRect(0.0f, static_cast<float>(kTopBarHeight) * scale, width,
               static_cast<float>(telemetryHeight) * scale);
    g.setColour(colour(bgRow1));
    g.fillRect(0.0f, static_cast<float>(kTopBarHeight + telemetryHeight) * scale, width,
               static_cast<float>(row1Height) * scale);
    g.setColour(colour(bgRow2));
    g.fillRect(0.0f, static_cast<float>(kTopBarHeight + telemetryHeight + row1Height) * scale,
               width, static_cast<float>(row2Height) * scale);
    if (drawerOpen_) {
        g.setColour(colour(bgDrawer));
        g.fillRect(0.0f, static_cast<float>(closedHeight) * scale, width,
                   static_cast<float>(drawerHeight) * scale);
    }
    g.setColour(colour(borderChassis));
    g.drawRect(getLocalBounds(), 1);
}

void MeshAudioProcessorEditor::resized() {
    scale_ = (getWidth() > 0) ? static_cast<float>(getWidth()) / static_cast<float>(closedWidth())
                              : 1.0f;
    content_->setBounds(0, 0, closedWidth(), logicalHeight_);
    content_->setTransform(juce::AffineTransform::scale(scale_));
}

void MeshAudioProcessorEditor::layoutContent() {
    if (content_ == nullptr) {
        return;
    }
    const int width = closedWidth();
    logo_->setBounds(16, 12, 22, 22);
    wordmark_.setBounds(46, 10, 50, 26);
    submark_.setBounds(108, 12, 120, 22);

    presetPrev_.setBounds(width / 2 - 122, 10, 24, 26);
    presetBox_.setBounds(width / 2 - 96, 10, 176, 26);
    presetNext_.setBounds(width / 2 + 82, 10, 24, 26);

    int x = width - 16;
    setupButton_.setBounds(x - 70, 10, 70, 26);
    x -= 76;
    bypass_->setBounds(x - 64, 10, 64, 26);
    x -= 70;
    delta_->setBounds(x - 68, 10, 68, 26);
    x -= 74;
    redo_.setBounds(x - 26, 10, 26, 26);
    x -= 32;
    undo_.setBounds(x - 26, 10, 26, 26);
    x -= 32;
    abCopy_.setBounds(x - 26, 10, 26, 26);
    x -= 32;
    abB_.setBounds(x - 26, 10, 26, 26);
    x -= 32;
    abA_.setBounds(x - 26, 10, 26, 26);

    telemetry_.setBounds(0, kTopBarHeight, width, telemetryHeight);

    const int bankWidth = (width - bridgeWidth) / 2;
    ch1Bank_->setBounds(0, kTopBarHeight + telemetryHeight, bankWidth, row1Height);
    ch2Bank_->setBounds(width - bankWidth, kTopBarHeight + telemetryHeight, bankWidth, row1Height);
    const int bridgeX = bankWidth;
    gang_->setBounds(bridgeX + 10, kTopBarHeight + telemetryHeight + 12, bridgeWidth - 20, 26);
    topology_->setBounds(bridgeX + 10, kTopBarHeight + telemetryHeight + 48, bridgeWidth - 20, 26);
    linkKnob_->setBounds(bridgeX + (bridgeWidth - 76) / 2, kTopBarHeight + telemetryHeight + 86, 76,
                         96);

    const int row2Y = kTopBarHeight + telemetryHeight + row1Height;
    const int sidechainWidth = 452;
    const int colorWidth = 204;
    sidechainHeader_.setBounds(16, row2Y + 8, 220, 14);
    sidechainStatus_.setBounds(sidechainWidth - 152, row2Y + 8, 136, 14);
    colorHeader_.setBounds(sidechainWidth + 16, row2Y + 8, 120, 14);
    colorBadge_.setBounds(sidechainWidth + colorWidth - 70, row2Y + 8, 54, 14);
    parallelHeader_.setBounds(sidechainWidth + colorWidth + 16, row2Y + 8, 200, 14);
    parallelStatus_.setBounds(width - 186, row2Y + 8, 170, 14);
    sidechainPlot_.setBounds(16, row2Y + 38, 102, 62);
    hpfKnob_->setBounds(132, row2Y + 26, 56, 94);
    tiltKnob_->setBounds(196, row2Y + 26, 56, 94);
    tap_->setBounds(340, row2Y + 34, 96, 24);
    source_->setBounds(340, row2Y + 64, 96, 24);
    listen_->setBounds(340, row2Y + 94, 96, 24);

    thdKnob_->setBounds(sidechainWidth + (colorWidth - 80) / 2, row2Y + 24, 80, 98);

    const int parallelX = sidechainWidth + colorWidth;
    mixKnob_->setBounds(parallelX + 20, row2Y + 26, 78, 96);
    autoGain_->setBounds(parallelX + 116, row2Y + 34, 160, 28);
    levelMatch_->setBounds(parallelX + 116, row2Y + 70, 160, 30);

    drawer_.setBounds(0, closedHeight, width, drawerHeight);
}

void MeshAudioProcessorEditor::updateEditorSize() {
    logicalHeight_ = drawerOpen_ ? openHeight : closedHeight;
    const float scale = (getWidth() > 0)
                            ? static_cast<float>(getWidth()) / static_cast<float>(closedWidth())
                            : 1.0f;
    const int minHeight = static_cast<int>(std::lround(static_cast<float>(logicalHeight_) * 0.75f));
    const int maxHeight = static_cast<int>(std::lround(static_cast<float>(logicalHeight_) * 2.0f));
    setResizeLimits(765, minHeight, 2040, maxHeight);
    if (auto* boundsConstrainer = getConstrainer()) {
        boundsConstrainer->setFixedAspectRatio(static_cast<double>(closedWidth()) /
                                               static_cast<double>(logicalHeight_));
    }
    content_->setSize(closedWidth(), logicalHeight_);
    setSize(static_cast<int>(std::lround(static_cast<float>(closedWidth()) * scale)),
            static_cast<int>(std::lround(static_cast<float>(logicalHeight_) * scale)));
    resized();
}

void MeshAudioProcessorEditor::setDrawerOpen(bool open) {
    if (drawerOpen_ == open) {
        return;
    }
    drawerOpen_ = open;
    setupButton_.setToggleState(open, juce::dontSendNotification);
    if (open) {
        drawer_.setAlpha(0.0f);
        drawer_.setVisible(true);
        drawerAnimator_.fadeIn(&drawer_, 160);
    } else {
        drawerAnimator_.cancelAnimation(&drawer_, false);
        drawer_.setAlpha(1.0f);
        drawer_.setVisible(false);
    }
    updateEditorSize();
}

bool MeshAudioProcessorEditor::contentFits() const {
    if (content_ == nullptr) {
        return false;
    }
    const auto bounds = content_->getLocalBounds();
    for (int index = 0; index < content_->getNumChildComponents(); ++index) {
        const auto* child = content_->getChildComponent(index);
        if ((child != nullptr) && child->isVisible() && !bounds.contains(child->getBounds())) {
            return false;
        }
    }
    return true;
}

void MeshAudioProcessorEditor::setScaleFactor(float scale) {
    const float clamped = juce::jlimit(0.75f, 2.0f, scale);
    setSize(static_cast<int>(std::lround(static_cast<float>(closedWidth()) * clamped)),
            static_cast<int>(std::lround(static_cast<float>(logicalHeight_) * clamped)));
    resized();
}

void MeshAudioProcessorEditor::showScaleMenu() {
    juce::PopupMenu menu;
    const float presets[] = {0.75f, 1.0f, 1.25f, 1.5f, 2.0f};
    for (int i = 0; i < 5; ++i) {
        const bool ticked = std::abs(scale_ - presets[i]) < 0.03f;
        menu.addItem(i + 1, juce::String(static_cast<int>(std::lround(presets[i] * 100.0f))) + "%",
                     true, ticked);
    }
    juce::Component::SafePointer<MeshAudioProcessorEditor> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options(), [safeThis, presets](int choice) {
        if ((safeThis != nullptr) && (choice >= 1) && (choice <= 5)) {
            safeThis->setScaleFactor(presets[choice - 1]);
        }
    });
}

void MeshAudioProcessorEditor::setBypassedAppearance(bool bypassed) {
    const float alpha = bypassed ? 0.56f : 1.0f;
    const float monoAlpha = monoLayout_ ? (0.38f * alpha) : alpha;
    for (auto* component :
         {static_cast<juce::Component*>(&telemetry_), static_cast<juce::Component*>(ch1Bank_.get()),
          static_cast<juce::Component*>(&sidechainPlot_),
          static_cast<juce::Component*>(hpfKnob_.get()),
          static_cast<juce::Component*>(tiltKnob_.get()), static_cast<juce::Component*>(tap_.get()),
          static_cast<juce::Component*>(source_.get()),
          static_cast<juce::Component*>(listen_.get()),
          static_cast<juce::Component*>(thdKnob_.get()),
          static_cast<juce::Component*>(mixKnob_.get()),
          static_cast<juce::Component*>(autoGain_.get()),
          static_cast<juce::Component*>(levelMatch_.get())}) {
        if (component != nullptr) {
            component->setAlpha(alpha);
        }
    }
    for (auto* component :
         {static_cast<juce::Component*>(ch2Bank_.get()), static_cast<juce::Component*>(gang_.get()),
          static_cast<juce::Component*>(topology_.get()),
          static_cast<juce::Component*>(linkKnob_.get())}) {
        if (component != nullptr) {
            component->setAlpha(monoAlpha);
        }
    }
    for (auto* label : {&sidechainHeader_, &sidechainStatus_, &colorHeader_, &colorBadge_,
                        &parallelHeader_, &parallelStatus_}) {
        label->setAlpha(alpha);
    }
}

void MeshAudioProcessorEditor::selectPreset(int index) {
    const auto presetNames = mesh::presets::names();
    if (presetNames.isEmpty()) {
        return;
    }
    const int count = presetNames.size();
    index = ((index % count) + count) % count;
    processor_.loadPresetState(mesh::presets::create(presetNames[index]));
    presetIndex_ = index;
    presetBox_.setSelectedItemIndex(index, juce::dontSendNotification);
    refreshTransportButtons();
}

void MeshAudioProcessorEditor::refreshTransportButtons() {
    const bool slotB = processor_.isSlotBActive();
    const bool canUndo = processor_.undoManager().canUndo();
    const bool canRedo = processor_.undoManager().canRedo();
    if (lastSlotBValid_ && (slotB == lastSlotB_) && (canUndo == lastCanUndo_) &&
        (canRedo == lastCanRedo_)) {
        return;
    }
    lastSlotBValid_ = true;
    lastSlotB_ = slotB;
    lastCanUndo_ = canUndo;
    lastCanRedo_ = canRedo;
    abA_.setToggleState(!slotB, juce::dontSendNotification);
    abB_.setToggleState(slotB, juce::dontSendNotification);
    undo_.setEnabled(canUndo);
    redo_.setEnabled(canRedo);
    abA_.setAlpha(slotB ? 0.55f : 1.0f);
    abB_.setAlpha(slotB ? 1.0f : 0.55f);
}

void MeshAudioProcessorEditor::timerCallback() {
    const int ch1 = 0;
    const int ch2 = 1;
    telemetry_.setLevels(processor_.inputRmsDb(ch1), processor_.inputRmsDb(ch2),
                         processor_.outputRmsDb(ch1), processor_.outputRmsDb(ch2),
                         processor_.channelGainReductionDb(ch1),
                         processor_.channelGainReductionDb(ch2));
    telemetry_.setModel(rawValue(mesh_ids::chThreshold[0]), rawValue(mesh_ids::chBias[0]),
                        rawValue(mesh_ids::calibration),
                        static_cast<int>(std::lround(rawValue(mesh_ids::tap))),
                        rawValue(mesh_ids::controlGang) >= 0.5f, rawValue(mesh_ids::detectorLink),
                        rawValue(mesh_ids::chInput[0]));
    telemetry_.setRouting(static_cast<int>(std::lround(rawValue(mesh_ids::topology))), monoLayout_);
    telemetry_.tick();

    const bool listen = rawValue(mesh_ids::listen) >= 0.5f;
    const bool external = rawValue(mesh_ids::source) >= 0.5f;
    sidechainPlot_.setModel(rawValue(mesh_ids::sidechainHpf), rawValue(mesh_ids::sidechainTilt),
                            listen);
    const int sidechainStatusMode = listen ? 2 : (external ? 1 : 0);
    if (sidechainStatusMode != lastSidechainStatusMode_) {
        lastSidechainStatusMode_ = sidechainStatusMode;
        sidechainStatus_.setText(listen ? "MONITORING KEY" : (external ? "EXTERNAL" : "INTERNAL"),
                                 juce::dontSendNotification);
    }

    const int liveOs = static_cast<int>(std::lround(rawValue(mesh_ids::liveOversampling)));
    const int renderOs = static_cast<int>(std::lround(rawValue(mesh_ids::renderOversampling)));
    const int phase = static_cast<int>(std::lround(rawValue(mesh_ids::phaseMode)));
    const int reportedLatency = processor_.getLatencySamples();
    const bool nonRealtime = processor_.isNonRealtime();
    const double rawSampleRate = processor_.getSampleRate();
    if ((liveOs != lastLatencyLiveOs_) || (renderOs != lastLatencyRenderOs_) ||
        (phase != lastLatencyPhase_) || (reportedLatency != lastLatencyReported_) ||
        (nonRealtime != lastLatencyNonRealtime_) || (rawSampleRate != lastLatencySampleRate_)) {
        lastLatencyLiveOs_ = liveOs;
        lastLatencyRenderOs_ = renderOs;
        lastLatencyPhase_ = phase;
        lastLatencyReported_ = reportedLatency;
        lastLatencyNonRealtime_ = nonRealtime;
        lastLatencySampleRate_ = rawSampleRate;
        const double displayRate = (rawSampleRate > 0.0) ? rawSampleRate : 48000.0;
        drawer_.setLatencyText(formatLatency(processor_.expectedLatencySamples(), displayRate));
    }

    ch1Bank_->refresh();
    ch2Bank_->refresh();
    refreshTransportButtons();

    const bool bypassed = rawValue(mesh_ids::bypass) >= 0.5f;
    if (bypassed != lastBypass_) {
        lastBypass_ = bypassed;
        setBypassedAppearance(bypassed);
    }

    const bool measuring = processor_.isLevelMatchMeasuring();
    const auto now = juce::Time::getMillisecondCounter();
    if (measuring) {
        const float progress =
            juce::jlimit(0.0f, 1.0f, static_cast<float>(now - levelMatchStartedMs_) / 3000.0f);
        levelMatch_->setState(true, progress, {});
        wasMeasuring_ = true;
    } else {
        if (wasMeasuring_) {
            wasMeasuring_ = false;
            if (processor_.levelMatchApplyCount() > levelMatchApplyCountBefore_) {
                flashText_ = "MATCHED " + formatSignedDb(processor_.lastLevelMatchTrimDb());
                flashUntilMs_ = now + 2500;
            }
        }
        const juce::String flash = (now < flashUntilMs_) ? flashText_ : juce::String();
        levelMatch_->setState(false, 0.0f, flash);
    }
}

float MeshAudioProcessorEditor::rawValue(const char* id) const {
    if (const auto* value = processor_.valueTreeState().getRawParameterValue(id)) {
        return value->load();
    }
    return 0.0f;
}
