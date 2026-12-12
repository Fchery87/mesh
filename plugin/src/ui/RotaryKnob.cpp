#include "RotaryKnob.h"

#include <cmath>

#include "MeshValueFormat.h"
#include "PluginProcessor.h"

namespace mesh::ui {
namespace {

constexpr float kStartDegrees = -135.0f;
constexpr float kEndDegrees = 135.0f;
constexpr float kDegreesToRadians = juce::MathConstants<float>::pi / 180.0f;

juce::Path arcPath(float centreX, float centreY, float radius, float fromDegrees, float toDegrees) {
    juce::Path path;
    path.addCentredArc(centreX, centreY, radius, radius, 0.0f, fromDegrees * kDegreesToRadians,
                       toDegrees * kDegreesToRadians, true);
    return path;
}

juce::Point<float> polar(float centreX, float centreY, float degrees, float radius) {
    const float radians = degrees * kDegreesToRadians;
    return {centreX + radius * std::sin(radians), centreY - radius * std::cos(radians)};
}

juce::String trimNumber(float value) {
    return juce::String(value, 2);
}

} // namespace

RotaryKnob::RotaryKnob(MeshAudioProcessor& processor, KnobStyle style)
    : processor_(processor), style_(std::move(style)) {
    parameter_ = dynamic_cast<juce::RangedAudioParameter*>(
        processor_.valueTreeState().getParameter(style_.parameterId));
    jassert(parameter_ != nullptr);
    choice_ = dynamic_cast<juce::AudioParameterChoice*>(parameter_);
    if (parameter_ != nullptr) {
        const auto& range = parameter_->getNormalisableRange();
        rangeMin_ = range.start;
        rangeMax_ = range.end;
        interval_ = range.interval;
    }

    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);

    editor_.setVisible(false);
    editor_.setFont(monoFont(10.5f));
    editor_.setJustification(juce::Justification::centred);
    editor_.setSelectAllWhenFocused(true);
    if (choice_ == nullptr) {
        editor_.setInputRestrictions(16, "0123456789.+- dDbBhHzZ%");
    }
    editor_.onReturnKey = [this] { commitEditor(); };
    editor_.onEscapeKey = [this] { closeEditor(); };
    editor_.onFocusLost = [this] {
        if (editorOpen_) {
            commitEditor();
        }
    };
    addChildComponent(editor_);

    if (parameter_ != nullptr) {
        attachment_ = std::make_unique<juce::ParameterAttachment>(
            *parameter_,
            [this](float value) {
                value_ = value;
                repaint();
            },
            &processor_.undoManager());
        attachment_->sendInitialUpdate();
    }
}

juce::Rectangle<float> RotaryKnob::knobArea() const {
    const float width = style_.size + 14.0f;
    const float height = style_.size + 10.0f;
    return {static_cast<float>(getWidth()) * 0.5f - width * 0.5f, 0.0f, width, height};
}

juce::Rectangle<int> RotaryKnob::valueArea() const {
    auto area = getLocalBounds();
    area.removeFromTop(static_cast<int>(std::round(style_.size + 10.0f)));
    area.removeFromTop(13);
    return area.removeFromTop(16).reduced(2, 0);
}

juce::String RotaryKnob::displayValue() const {
    return style_.format ? style_.format(value_) : trimNumber(value_);
}

float RotaryKnob::snap(float value, bool shift) const {
    float snapped = juce::jlimit(rangeMin_, rangeMax_, value);
    if (!shift) {
        if (style_.detent > 0.0f) {
            snapped = std::round(snapped / style_.detent) * style_.detent;
        } else if (interval_ > 0.0f) {
            snapped = std::round(snapped / interval_) * interval_;
        }
    }
    if (style_.hpfSnap) {
        if (snapped < 12.0f) {
            snapped = 0.0f;
        } else if (snapped < 20.0f) {
            snapped = 20.0f;
        }
    }
    return juce::jlimit(rangeMin_, rangeMax_, snapped);
}

void RotaryKnob::paint(juce::Graphics& g) {
    const auto area = knobArea();
    const float radius = style_.size * 0.42f;
    const float centreX = area.getCentreX();
    const float centreY = area.getY() + (style_.size * 0.5f) + 5.0f;
    const float range = (rangeMax_ > rangeMin_) ? (rangeMax_ - rangeMin_) : 1.0f;
    const float normalised = juce::jlimit(0.0f, 1.0f, (value_ - rangeMin_) / range);
    const float angle = kStartDegrees + normalised * (kEndDegrees - kStartDegrees);

    // Ticks.
    g.setColour(colour(tickMark));
    for (int i = 0; i < style_.ticks; ++i) {
        const float fraction = (style_.ticks > 1)
                                   ? static_cast<float>(i) / static_cast<float>(style_.ticks - 1)
                                   : 0.0f;
        const float tickDegrees = kStartDegrees + fraction * (kEndDegrees - kStartDegrees);
        const float outer = radius + 9.2f;
        const bool major =
            (i == 0) || (i == style_.ticks - 1) || (style_.bipolar && (i == style_.ticks / 2));
        const float inner = radius + (major ? 10.5f : 8.6f);
        g.drawLine({polar(centreX, centreY, tickDegrees, inner),
                    polar(centreX, centreY, tickDegrees, outer)},
                   1.0f);
    }

    // Track and value arcs.
    const auto track = arcPath(centreX, centreY, radius + 4.0f, kStartDegrees, kEndDegrees);
    g.setColour(colour(knobTrack));
    g.strokePath(track, juce::PathStrokeType(2.4f, juce::PathStrokeType::curved,
                                             juce::PathStrokeType::rounded));

    float fromAngle = kStartDegrees;
    if (style_.bipolar) {
        fromAngle = kStartDegrees + 0.5f * (kEndDegrees - kStartDegrees);
    }
    if (std::abs(angle - fromAngle) > 0.4f) {
        const auto arc = arcPath(centreX, centreY, radius + 4.0f, std::min(fromAngle, angle),
                                 std::max(fromAngle, angle));
        g.setColour(colour(style_.oxide ? accentOxide : accentBrass));
        g.strokePath(arc, juce::PathStrokeType(2.6f, juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded));
    }

    // Body and cap.
    g.setColour(colour(knobShadow));
    g.fillEllipse(centreX - radius * 0.94f, centreY - radius * 0.94f + 1.2f, radius * 1.88f,
                  radius * 1.88f);
    g.setColour(colour(bgKnobBody));
    g.fillEllipse(centreX - radius * 0.94f, centreY - radius * 0.94f, radius * 1.88f,
                  radius * 1.88f);
    g.setColour(colour(borderKnob));
    g.drawEllipse(centreX - radius * 0.94f, centreY - radius * 0.94f, radius * 1.88f,
                  radius * 1.88f, 1.15f);

    const juce::Rectangle<float> cap(centreX - radius * 0.77f, centreY - radius * 0.77f,
                                     radius * 1.54f, radius * 1.54f);
    juce::ColourGradient capGradient(colour(bgKnobCapTop), cap.getX(), cap.getY(),
                                     colour(bgKnobCapBottom), cap.getX(), cap.getBottom(), false);
    g.setGradientFill(capGradient);
    g.fillEllipse(cap);
    g.setColour(colour(knobHighlight));
    g.drawEllipse(cap, 0.9f);

    // Pointer.
    g.setColour(colour(inkBright));
    g.drawLine({polar(centreX, centreY, angle, radius * 0.30f),
                polar(centreX, centreY, angle, radius * 0.84f)},
               2.2f);

    // Label and readout.
    auto below = getLocalBounds();
    below.removeFromTop(static_cast<int>(std::round(style_.size + 10.0f)));
    g.setFont(sansFont(10.0f, true));
    g.setColour(colour(inkSecondary));
    g.drawText(style_.label.toUpperCase(), below.removeFromTop(13), juce::Justification::centred,
               false);

    g.setFont(monoFont(10.5f));
    g.setColour(editorOpen_ ? colour(accentBrass) : colour(inkPrimary));
    g.drawText(displayValue(), below.removeFromTop(16), juce::Justification::centred, false);
}

void RotaryKnob::resized() {
    editor_.setBounds(valueArea());
}

void RotaryKnob::applyValue(float value) {
    value_ = value;
    processor_.setGangedParameterValue(style_.parameterId, value);
    repaint();
}

void RotaryKnob::mouseDown(const juce::MouseEvent& event) {
    if (event.mods.isAltDown() || event.mods.isPopupMenu()) {
        processor_.setParameterToDefault(style_.parameterId);
        repaint();
        return;
    }
    dragging_ = true;
    dragStartValue_ = value_;
    processor_.beginParameterGesture(style_.parameterId);
}

void RotaryKnob::mouseDrag(const juce::MouseEvent& event) {
    if (!dragging_) {
        return;
    }
    const float sensitivity = event.mods.isShiftDown() ? 520.0f : 155.0f;
    const float range = rangeMax_ - rangeMin_;
    // Screen Y grows downward in JUCE, so upward drag produces negative delta Y.
    const float distance = -static_cast<float>(event.getDistanceFromDragStartY());
    const float next = dragStartValue_ + (distance / sensitivity) * range;
    applyValue(snap(next, event.mods.isShiftDown()));
}

void RotaryKnob::mouseUp(const juce::MouseEvent&) {
    if (!dragging_) {
        return;
    }
    dragging_ = false;
    processor_.endParameterGesture(style_.parameterId);
}

void RotaryKnob::mouseWheelMove(const juce::MouseEvent& event,
                                const juce::MouseWheelDetails& wheel) {
    const float direction = (wheel.deltaY > 0.0f) ? 1.0f : -1.0f;
    if (std::abs(wheel.deltaY) < 1.0e-4f) {
        return;
    }
    float step = (style_.detent > 0.0f) ? style_.detent : interval_;
    if (step <= 0.0f) {
        step = (rangeMax_ - rangeMin_) / 32.0f;
    }
    if (event.mods.isShiftDown()) {
        step = (rangeMax_ - rangeMin_) / 100.0f;
    }
    float next = juce::jlimit(rangeMin_, rangeMax_, value_ + direction * step);
    if (style_.hpfSnap) {
        if ((direction > 0.0f) && (value_ == 0.0f)) {
            next = 20.0f;
        } else if ((direction < 0.0f) && (next < 20.0f)) {
            next = 0.0f;
        }
    }
    processor_.beginParameterGesture(style_.parameterId);
    applyValue(snap(next, event.mods.isShiftDown()));
    processor_.endParameterGesture(style_.parameterId);
}

void RotaryKnob::mouseDoubleClick(const juce::MouseEvent&) {
    openEditor();
}

void RotaryKnob::openEditor() {
    if (parameter_ == nullptr) {
        return;
    }
    editorOpen_ = true;
    if (choice_ != nullptr) {
        const auto index = juce::jlimit(0, choice_->getAllValueStrings().size() - 1,
                                        static_cast<int>(std::lround(value_)));
        editor_.setText(choice_->getAllValueStrings()[index], false);
    } else {
        editor_.setText(trimNumber(value_), false);
    }
    editor_.setBounds(valueArea());
    editor_.setVisible(true);
    editor_.toFront(true);
    editor_.grabKeyboardFocus();
    editor_.selectAll();
    repaint();
}

void RotaryKnob::commitEditor() {
    if (!editorOpen_) {
        return;
    }
    editorOpen_ = false;
    editor_.setVisible(false);

    if (choice_ != nullptr) {
        const int index = choice_->getAllValueStrings().indexOf(editor_.getText().trim(), true);
        if (index >= 0) {
            processor_.beginParameterGesture(style_.parameterId);
            applyValue(static_cast<float>(index));
            processor_.endParameterGesture(style_.parameterId);
        }
        repaint();
        return;
    }

    float parsed = 0.0f;
    if (parseParameterText(editor_.getText(), rangeMin_, rangeMax_, style_.hpfSnap, parsed)) {
        processor_.beginParameterGesture(style_.parameterId);
        applyValue(snap(parsed, true));
        processor_.endParameterGesture(style_.parameterId);
    }
    repaint();
}

void RotaryKnob::closeEditor() {
    editorOpen_ = false;
    editor_.setVisible(false);
    repaint();
}

} // namespace mesh::ui
