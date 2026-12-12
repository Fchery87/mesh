#include "SetupDrawer.h"

#include "MeshLookAndFeel.h"
#include "MeshValueFormat.h"
#include "ParameterLayout.h"
#include "PluginProcessor.h"
#include "mesh_dsp/params.h"

namespace mesh::ui {
namespace {

juce::Label& styleLabel(juce::Label& label, float size, juce::Colour colourValue,
                        juce::Justification justification = juce::Justification::centredLeft) {
    label.setFont(monoFont(size));
    label.setColour(juce::Label::textColourId, colourValue);
    label.setJustificationType(justification);
    return label;
}

} // namespace

SetupDrawer::SetupDrawer(MeshAudioProcessor& processor, MeshLookAndFeel& lookAndFeel)
    : processor_(processor), calibrationLock_(processor, mesh_ids::calibrationLock, "CALIBRATION",
                                              "UNLOCK", "LOCKED", PillStyle::brass),
      seedLock_(processor, mesh_ids::seedLock, "UNIT SEED", "UNLOCK", "LOCKED", PillStyle::brass),
      liveOversampling_(processor, mesh_ids::liveOversampling, {"Off", "2x", "4x", "8x"}, true),
      phaseMode_(processor, mesh_ids::phaseMode, {"MIN", "LIN"}, true),
      renderOversampling_(processor, mesh_ids::renderOversampling, {"Same", "2x", "4x", "8x"},
                          false) {
    setLookAndFeel(&lookAndFeel);

    calibration_.setSliderStyle(juce::Slider::LinearHorizontal);
    calibration_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    calibration_.setRange(mesh_dsp::kCalibrationMinDbfs, mesh_dsp::kCalibrationMaxDbfs, 0.1);
    calibrationAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.valueTreeState(), mesh_ids::calibration, calibration_);
    calibration_.onValueChange = [this] {
        calibrationValue_.setText(formatCalibration(static_cast<float>(calibration_.getValue())),
                                  juce::dontSendNotification);
    };
    addAndMakeVisible(calibration_);

    balance_.setSliderStyle(juce::Slider::LinearHorizontal);
    balance_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    balance_.setRange(-100.0, 100.0, 1.0);
    balance_.setDoubleClickReturnValue(true, 0.0);
    balanceAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor_.valueTreeState(), mesh_ids::balance, balance_);
    balance_.onValueChange = [this] {
        balanceValue_.setText(formatBalance(static_cast<float>(balance_.getValue())),
                              juce::dontSendNotification);
    };
    addAndMakeVisible(balance_);

    styleLabel(calibrationValue_, 10.5f, colour(accentBrassText),
               juce::Justification::centredRight);
    styleLabel(balanceValue_, 10.5f, colour(inkPrimary), juce::Justification::centredRight);
    addAndMakeVisible(calibrationValue_);
    addAndMakeVisible(balanceValue_);
    calibration_.onValueChange();
    balance_.onValueChange();

    addAndMakeVisible(calibrationLock_);
    addAndMakeVisible(seedLock_);

    seedEditor_.setFont(monoFont(11.0f));
    seedEditor_.setJustification(juce::Justification::centred);
    seedEditor_.setInputRestrictions(4, "0123456789");
    seedEditor_.onTextChange = [this] { seedEditing_ = true; };
    seedEditor_.onReturnKey = [this] { commitSeed(); };
    seedEditor_.onFocusLost = [this] { commitSeed(); };
    addAndMakeVisible(seedEditor_);

    seedRandom_.onClick = [this] {
        const int value = juce::Random::getSystemRandom().nextInt(juce::Range<int>(1, 10000));
        processor_.beginParameterGesture(mesh_ids::unitSeed);
        processor_.setGangedParameterValue(mesh_ids::unitSeed, static_cast<float>(value));
        processor_.endParameterGesture(mesh_ids::unitSeed);
    };
    seedIdeal_.onClick = [this] {
        processor_.beginParameterGesture(mesh_ids::unitSeed);
        processor_.setGangedParameterValue(mesh_ids::unitSeed, 0.0f);
        processor_.endParameterGesture(mesh_ids::unitSeed);
    };
    addAndMakeVisible(seedRandom_);
    addAndMakeVisible(seedIdeal_);

    if (auto* seedParameter = dynamic_cast<juce::RangedAudioParameter*>(
            processor_.valueTreeState().getParameter(mesh_ids::unitSeed))) {
        seedAttachment_ = std::make_unique<juce::ParameterAttachment>(
            *seedParameter,
            [this](float value) {
                if (!seedEditing_) {
                    seedEditor_.setText(juce::String(static_cast<int>(std::lround(value))), false);
                }
            },
            &processor_.undoManager());
        seedAttachment_->sendInitialUpdate();
    }

    addAndMakeVisible(liveOversampling_);
    addAndMakeVisible(phaseMode_);
    addAndMakeVisible(renderOversampling_);

    styleLabel(liveOsLabel_, 9.5f, colour(inkMuted));
    liveOsLabel_.setText("LIVE OS", juce::dontSendNotification);
    styleLabel(phaseLabel_, 9.5f, colour(inkMuted));
    phaseLabel_.setText("PHASE", juce::dontSendNotification);
    styleLabel(renderLabel_, 9.5f, colour(inkMuted));
    renderLabel_.setText("RENDER OS", juce::dontSendNotification);
    addAndMakeVisible(liveOsLabel_);
    addAndMakeVisible(phaseLabel_);
    addAndMakeVisible(renderLabel_);

    styleLabel(latencyLabel_, 10.0f, colour(accentBrass), juce::Justification::centredRight);
    latencyLabel_.setText("-", juce::dontSendNotification);
    addAndMakeVisible(latencyLabel_);
}

void SetupDrawer::setLatencyText(const juce::String& text) {
    if (latencyLabel_.getText() != text) {
        latencyLabel_.setText(text, juce::dontSendNotification);
    }
}

SetupDrawer::~SetupDrawer() {
    setLookAndFeel(nullptr);
}

void SetupDrawer::commitSeed() {
    if (!seedEditing_) {
        return;
    }
    seedEditing_ = false;
    const int value = juce::jlimit(0, mesh_dsp::kUnitSeedMax, seedEditor_.getText().getIntValue());
    processor_.beginParameterGesture(mesh_ids::unitSeed);
    processor_.setGangedParameterValue(mesh_ids::unitSeed, static_cast<float>(value));
    processor_.endParameterGesture(mesh_ids::unitSeed);
    seedEditor_.setText(juce::String(value), false);
}

void SetupDrawer::paint(juce::Graphics& g) {
    g.fillAll(colour(bgDrawer));
    g.setColour(colour(borderControl));
    g.drawLine(0.0f, 0.5f, static_cast<float>(getWidth()), 0.5f, 1.0f);

    const int width = getWidth();
    const int inset = 16;
    const int gap = 16;
    const float weights[] = {1.15f, 1.15f, 1.0f, 1.6f};
    float totalWeight = 0.0f;
    for (const float weight : weights) {
        totalWeight += weight;
    }
    const float available = static_cast<float>(width - inset * 2 - gap * 3);
    float x = static_cast<float>(inset);
    for (int i = 0; i < 4; ++i) {
        const float cellWidth = available * (weights[i] / totalWeight);
        if (i > 0) {
            g.setColour(colour(drawerDivider));
            g.drawLine(x - gap * 0.5f, 12.0f, x - gap * 0.5f,
                       static_cast<float>(getHeight()) - 12.0f, 1.0f);
        }
        x += cellWidth + gap;
    }

    g.setFont(monoFont(9.5f));
    const auto cell = [&](int index) {
        float left = static_cast<float>(inset);
        for (int i = 0; i < index; ++i) {
            left += available * (weights[i] / totalWeight) + gap;
        }
        return juce::Rectangle<float>(left, 14.0f, available * (weights[index] / totalWeight),
                                      static_cast<float>(getHeight()) - 28.0f);
    };

    g.setColour(colour(inkMuted));
    auto c0 = cell(0);
    g.drawText("CALIBRATION (0 VU)", c0.removeFromTop(16.0f).withWidth(c0.getWidth() - 64.0f),
               juce::Justification::centredLeft, false);
    auto c1 = cell(1);
    g.drawText("PUSH-PULL BALANCE", c1.removeFromTop(16.0f), juce::Justification::centredLeft,
               false);
    auto c2 = cell(2);
    g.drawText("UNIT SEED", c2.removeFromTop(16.0f).withWidth(c2.getWidth() - 64.0f),
               juce::Justification::centredLeft, false);
    auto c3 = cell(3);
    g.drawText("OVERSAMPLING & PHASE", c3.removeFromTop(16.0f).withWidth(c3.getWidth() - 124.0f),
               juce::Justification::centredLeft, false);
}

void SetupDrawer::resized() {
    const int inset = 16;
    const int gap = 16;
    const float weights[] = {1.15f, 1.15f, 1.0f, 1.6f};
    float totalWeight = 0.0f;
    for (const float weight : weights) {
        totalWeight += weight;
    }
    const float available = static_cast<float>(getWidth() - inset * 2 - gap * 3);

    juce::Rectangle<float> cells[4];
    float x = static_cast<float>(inset);
    for (int i = 0; i < 4; ++i) {
        const float width = available * (weights[i] / totalWeight);
        cells[i] = {x, 14.0f, width, static_cast<float>(getHeight()) - 28.0f};
        x += width + gap;
    }

    auto cell0 = cells[0];
    cell0.removeFromTop(20.0f);
    auto calibrationRow = cell0.removeFromTop(24.0f);
    calibrationLock_.setBounds(static_cast<int>(cells[0].getRight() - 58.0f),
                               static_cast<int>(cells[0].getY() + 1.0f), 58, 17);
    calibrationValue_.setBounds(calibrationRow.removeFromRight(66.0f).toNearestInt());
    calibration_.setBounds(calibrationRow.reduced(0.0f, 4.0f).toNearestInt());

    auto cell1 = cells[1];
    cell1.removeFromTop(20.0f);
    balanceValue_.setBounds(cell1.removeFromTop(16.0f).toNearestInt());
    balance_.setBounds(cell1.removeFromTop(24.0f).reduced(0.0f, 4.0f).toNearestInt());

    auto cell2 = cells[2];
    cell2.removeFromTop(20.0f);
    seedLock_.setBounds(static_cast<int>(cells[2].getRight() - 58.0f),
                        static_cast<int>(cells[2].getY() + 1.0f), 58, 17);
    auto seedRow = cell2.removeFromTop(26.0f);
    seedEditor_.setBounds(seedRow.removeFromLeft(56.0f).toNearestInt());
    seedRow.removeFromLeft(4.0f);
    seedRandom_.setBounds(seedRow.removeFromLeft(38.0f).toNearestInt());
    seedRow.removeFromLeft(4.0f);
    seedIdeal_.setBounds(seedRow.removeFromLeft(46.0f).toNearestInt());

    auto cell3 = cells[3];
    cell3.removeFromTop(20.0f);
    latencyLabel_.setBounds(static_cast<int>(cells[3].getRight() - 120.0f),
                            static_cast<int>(cells[3].getY() + 1.0f), 120, 15);
    auto liveRow = cell3.removeFromTop(24.0f);
    liveOsLabel_.setBounds(liveRow.removeFromLeft(44.0f).toNearestInt());
    liveOversampling_.setBounds(liveRow.removeFromLeft(124.0f).toNearestInt());
    liveRow.removeFromLeft(6.0f);
    phaseLabel_.setBounds(liveRow.removeFromLeft(38.0f).toNearestInt());
    phaseMode_.setBounds(liveRow.toNearestInt());
    cell3.removeFromTop(5.0f);
    auto renderRow = cell3.removeFromTop(22.0f);
    renderLabel_.setBounds(renderRow.removeFromLeft(70.0f).toNearestInt());
    renderOversampling_.setBounds(renderRow.removeFromLeft(150.0f).toNearestInt());
}

} // namespace mesh::ui
