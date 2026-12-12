#pragma once

#include <juce_graphics/juce_graphics.h>

namespace mesh::ui {

// Precision Slate tokens from docs/DESIGN.md. Every component reads these; do
// not hardcode colours elsewhere.
inline constexpr juce::uint32 bgChassis = 0xff17191c;
inline constexpr juce::uint32 bgTopBar = 0xff131518;
inline constexpr juce::uint32 bgTelemetry = 0xff121417;
inline constexpr juce::uint32 bgRow1 = 0xff1a1d21;
inline constexpr juce::uint32 bgBridge = 0xff15171b;
inline constexpr juce::uint32 bgRow2 = 0xff181a1e;
inline constexpr juce::uint32 bgDrawer = 0xff121417;
inline constexpr juce::uint32 bgControl = 0xff1c1f24;
inline constexpr juce::uint32 bgControlHover = 0xff262a31;
inline constexpr juce::uint32 bgSegmentTrack = 0xff14161a;
inline constexpr juce::uint32 bgSegmentActive = 0xff2b3038;
inline constexpr juce::uint32 bgKnobBody = 0xff242830;
inline constexpr juce::uint32 bgKnobCapTop = 0xff2c313b;
inline constexpr juce::uint32 bgKnobCapBottom = 0xff181b20;
inline constexpr juce::uint32 bgGangedTint = 0x06c89b54;
inline constexpr juce::uint32 borderChassis = 0xff2c3037;
inline constexpr juce::uint32 borderHairline = 0xff262a31;
inline constexpr juce::uint32 borderControl = 0xff2e333c;
inline constexpr juce::uint32 borderControlHover = 0xff444b57;
inline constexpr juce::uint32 borderKnob = 0xff3c424e;
inline constexpr juce::uint32 borderLogo = 0xff3a3f49;
inline constexpr juce::uint32 knobTrack = 0xff2a2e36;
inline constexpr juce::uint32 knobShadow = 0x38000000;
inline constexpr juce::uint32 knobHighlight = 0x12ffffff;
inline constexpr juce::uint32 drawerDivider = 0xff22262d;
inline constexpr juce::uint32 tickMark = 0xff3f4652;
inline constexpr juce::uint32 gridLine = 0xff20242c;
inline constexpr juce::uint32 inkPrimary = 0xffe4e7ec;
inline constexpr juce::uint32 inkBright = 0xffeef0f4;
inline constexpr juce::uint32 inkSecondary = 0xff8e95a0;
inline constexpr juce::uint32 inkMuted = 0xff7c8390;
inline constexpr juce::uint32 inkScale = 0xff5c6370;
inline constexpr juce::uint32 accentBrass = 0xffc89b54;
inline constexpr juce::uint32 accentBrassText = 0xffe7c68c;
inline constexpr juce::uint32 accentBrassFill = 0x24c89b54;
inline constexpr juce::uint32 accentOxide = 0xffb86b4b;
inline constexpr juce::uint32 accentOxideText = 0xffe8a78c;
inline constexpr juce::uint32 accentOxideFill = 0x2eb86b4b;
inline constexpr juce::uint32 meterVuLow = 0xff5d6a78;
inline constexpr juce::uint32 meterVuMid = 0xff98a8b8;
inline constexpr juce::uint32 meterVuHot = 0xffc89b54;
inline constexpr juce::uint32 scCurveNormal = 0xff8b9ab0;
inline constexpr juce::uint32 scCurveListen = 0xffe7c68c;

inline juce::Colour colour(juce::uint32 argb) {
    return juce::Colour(argb);
}

// Logical geometry at 100% scale.
inline constexpr int baseWidth = 1020;
inline constexpr int closedHeight = 564;
inline constexpr int openHeight = 700;
inline constexpr int drawerHeight = 136;
inline constexpr int topBarHeight = 46;
inline constexpr int telemetryHeight = 142;
inline constexpr int row1Height = 236;
inline constexpr int row2Height = 140;
inline constexpr int bridgeWidth = 144;
inline constexpr int vuPanelWidth = 230;
inline constexpr int curvePanelWidth = 205;

inline juce::Font sansFont(float height, bool bold = false) {
    return juce::Font(
        juce::FontOptions("Segoe UI", height, bold ? juce::Font::bold : juce::Font::plain));
}

inline juce::Font monoFont(float height, bool bold = false) {
    return juce::Font(
        juce::FontOptions("Consolas", height, bold ? juce::Font::bold : juce::Font::plain));
}

} // namespace mesh::ui
