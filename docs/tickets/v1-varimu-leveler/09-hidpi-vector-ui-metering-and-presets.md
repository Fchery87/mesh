# 09: Build resizable HiDPI vector UI, drawer, VU/GR history metering, and factory presets

Status: in review
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#5-studio-ui-metering-presets-and-state-persistence)
UI Design: [DESIGN.md](../../DESIGN.md) (Precision Slate; prototype: [ui-prototypes.html](../../../plugin/prototype/ui-prototypes.html))
Blocked by: 08
Size: medium

## Goal

Deliver the uncluttered two-row studio UI, collapsible advanced drawer, rolling VU/GR history meter, keyboard value entry, curated factory presets, and verify live behavior in the Standalone app and user DAWs.

## Done when

- [x] Front panel displays only primary mixing controls in a clean two-row layout (Ch1/Ch2 Input, Threshold, Bias, Time/VAR with Attack/Release revealed when VAR is active, Output, Control Gang, Stereo Topology + Detector Link, THD/Color, Sidechain HPF/Tilt/Tap/Source/Listen, Mix, Auto Gain, Level-Match, True Bypass, Delta, plus Preset bar, A/B, and Undo/Redo).
- [x] Collapsible Drawer houses Calibration (with Preset Lock toggle), Balance, Unit Seed (with Lock), Live/Render Oversampling, and Phase Mode without cluttering the main panel.
- [x] Vector UI resizes smoothly between 75% and 200% scale on standard and HiDPI Windows displays with zero overlapping or clipped controls/labels, and double-clicking any knob accepts direct keyboard numeric entry (handling out-of-range or non-numeric input gracefully by clamping or reverting).
- [x] Lock-free meter bridge feeds smooth VU and GR meters plus a rolling GR history trace at 60 Hz without touching the audio thread.
- [x] Curated factory presets (e.g., Mix Bus Glue, Drum Bus Punch, Vocal Smooth, Parallel Smash, M/S Width) load cleanly while respecting Calibration and Unit Seed locks, and pass the automated forbidden-trademark string scan.
- [x] `pluginval validate --strictness-level 10` (including editor open/close/resize checks) still passes with zero errors, and Standalone `Mesh.exe` launches cleanly.
- [x] Unhappy path handled: closing/reopening the editor rapidly during active audio or loading presets while the Drawer is toggled causes no leaks, dangling listeners, or audio glitches.
- [x] Live DAW smoke-test checklist is ready for human verification in the studio DAWs (`verify-live`).

## Notes

- Files likely touched: `plugin/src/PluginEditor.h`, `plugin/src/PluginEditor.cpp`, `plugin/src/ui/...`, `plugin/src/FactoryPresets.cpp`, `tests/plugin/plugin_tests.cpp`.
- Test seams: `mesh_plugin_tests`, `pluginval` v2 (editor checks), Standalone `Mesh.exe`, and manual DAW smoke test.

## Implementation notes

- The UI follows `docs/DESIGN.md` "Precision Slate" and prototype variant A (`?variant=A`). All colors live in `ui/MeshPalette.h`; knobs, meters and plots are JUCE vector paths, not bitmaps.
- `plugin/src/ui/`: `RotaryKnob` (155/520 px drag, wheel detents, Alt/right-click reset, inline numeric entry), `SegmentedControl`, `TogglePill`, `TelemetryPanel` (VU/GR bars, 180-sample 60 Hz history, analytic 6386 curve), `SidechainPlot`, `SetupDrawer`, `MeshLookAndFeel`, `MeshValueFormat` (time table, formatting, shared numeric parser).
- `MeshAudioProcessor` now publishes per-channel block RMS (pre/post), per-channel GR and calibration/seed/LUFS atomics for the 60 Hz timer. The audio thread only writes atomics; the editor only reads them.
- The editor lays out in 1020 x 564 logical coordinates (1020 x 700 open) inside a transformed content component, with a 75%-200% aspect-locked resizer and a 160 ms drawer fade-in.
- `plugin/src/FactoryPresets.cpp` builds APVTS `MeshState` trees for Init, Mix Bus Glue, Drum Bus Punch, Vocal Smooth, Parallel Smash and M/S Width. Loading goes through `loadPresetState()` so locked Calibration/Unit Seed are preserved.
- Tests: 25 `mesh_plugin_tests` cases, including numeric parser clamp/revert/HPF snap, preset+lock loading, editor paint at 75/100/125/150/200%, drawer toggling, 8x rapid editor create/destroy during audio, and preset loads while the Drawer toggles.
- Manual studio sign-off: `docs/handoffs/2026-12-11-ticket-09-daw-smoke.md`.
