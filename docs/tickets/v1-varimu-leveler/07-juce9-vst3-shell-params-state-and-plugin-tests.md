# 07: Scaffold JUCE 9 VST3 and Standalone shell, static parameter schema, state, presets, and mesh_plugin_tests

Status: done
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#5-studio-ui-metering-presets-and-state-persistence)
Blocked by: 01
Size: medium

## Goal

Stand up the JUCE 9 Windows x64 VST3 (`Mesh`, plugin code `Msh1`) and Standalone targets, the complete static parameter tree, state serialization, preset/A-B/Undo infrastructure, and headless `mesh_plugin_tests` against `mesh_dsp`.

## Done when

- [x] JUCE 9 is vetted via `vet-dependency` and pinned at an exact git tag/commit in CMake (`FetchContent` or git submodule), building `Mesh.vst3` and `Mesh.exe` (Standalone) into `build/` without touching `C:\Program Files\Common Files\VST3`.
- [x] `AudioProcessor` exposes the complete static VST3 parameter schema from the spec (Ch1/Ch2 automatable & discrete params, global automatable & discrete params, non-automatable config state, `kIsBypass` True Bypass) and supports Mono, Stereo, and optional Mono/Stereo External Sidechain bus layouts.
- [x] `PreSonus::IGainReductionInfo` is implemented via `JUCE_VST3ClientExtensions` reporting live `max(Ch1, Ch2)` GR to supporting VST3 hosts.
- [x] `setNonRealtime()` and live OS/Phase changes update `setLatencySamples()` strictly off the audio thread (`prepareToPlay` or `AsyncUpdater`), never inside `processBlock`.
- [x] State serialization (`getStateInformation` / `setStateInformation`) stores a versioned payload including all parameters, Calibration + Lock, Unit Seed + Lock, and A/B slots; Preset loading preserves locked Calibration and Unit Seed; A/B switching and Undo/Redo work cleanly.
- [x] `tests/mesh_plugin_tests` (headless CTest target linking the JUCE `AudioProcessor` without GUI) passes checks for: bus layouts, state round-trip, preset Calibration/Seed locks, A/B & Undo/Redo, `< 50 ms` processor instantiation time, and zero forbidden trademark strings (`cockos-effects`, `Fairchild`, `UnFairchild`, `Teletronix`, `LA-2A`) across metadata, parameter names, and presets.
- [x] Unhappy path handled: feeding empty, truncated, random garbage, or unknown future-version blobs into `setStateInformation` falls back cleanly to defaults without crashing or producing non-finite audio.
- [x] Tests cover each item above and the full check suite passes.

## Notes

- Files likely touched: `CMakeLists.txt`, `plugin/CMakeLists.txt`, `plugin/src/PluginProcessor.h`, `plugin/src/PluginProcessor.cpp`, `plugin/src/ParameterLayout.h`, `plugin/src/PresetManager.h`, `tests/plugin/plugin_tests.cpp`.
- Test seam: `mesh_plugin_tests` (CTest).
- Can run in parallel with Tickets 02 through 05 by binding initially to `mesh_dsp`'s `MeshEngine` header.

## Implementation notes

- JUCE `9.0.6` is fetched at tag `9.0.6` (commit `654bdbc7a9db0dae90849b44abe91f339e9f0768`) into `build/<preset>/_deps`; nothing is copied to the system VST3 folder.
- The shared `mesh_plugin_core` static library holds the processor/parameter/state code; `Mesh` (VST3 + Standalone) and the headless `mesh_plugin_tests` both link it.
- Parameters are observed with `AudioProcessorValueTreeState::Listener` so automation is applied at the next block boundary. Only `Live/Render Oversampling`, `Phase Mode` and `setNonRealtime()` trigger an `AsyncUpdater`, which is the only place `setLatencySamples()` is called after `prepareToPlay()`.
- `MeshEngine` now pre-builds all eight factor/phase oversamplers (audio and sidechain) in `prepare()`, so live configuration changes are allocation-free on the audio thread.
- A/B uses `AudioProcessorValueTreeState::replaceState()`, which is JUCE's standard state-swap path and clears the Undo history on each switch. Edits made after a switch undo/redo normally. Preset load uses the same primitive and restores locked Calibration/Unit Seed afterwards.
- `PreSonus::IGainReductionInfo::getGainReductionValueInDb()` returns `0.0` or a negative dB value, per the PreSonus extension contract, from the live `max(Ch1, Ch2)` gain reduction.
- No editor exists yet (`hasEditor()` is `false`); the vector UI, Level-Match button and preset bar arrive with ticket 08. `applyLevelMatch()` is the message-thread seam the UI will call.
