# 11: Resolve plugin shell, state integrity, PreSonus IID, UI blockers, and Shipwright docs

Status: done
Branch: fix/ticket-10-dsp-blockers
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#5-studio-ui-metering-presets-and-state-persistence)
Blocked by: 10
Size: medium

## Goal

Fix all plugin-layer, state-serialization, Windows VST3 PreSonus IID, audio-thread safety, and Precision Slate UI blockers and should-fix items, and bring `AGENTS.md` and ticket docs up to date.

## Done when

- [x] `setStateInformation` strips `stateVersion`/`slotA`/`slotB`/`activeSlotB` before `replaceState()` and slot copies (eliminating exponential recursive XML growth), validates strict `"stateVersion" == "1"` and `hasType` on `slotA`/`slotB`, enforces `1 MiB` max payload, and strictly sanitizes `<PARAM>` values via `std::strtod` while keeping valid `stateVersion 1` blobs compatible.
- [x] `PreSonus::IGainReductionInfo` matches the exact Windows `COM_COMPATIBLE` 16-byte `Steinberg::TUID` layout, null-checks `iid`/`obj`, and `mesh_plugin_tests` verifies the exact COM byte layout.
- [x] Zero `triggerAsyncUpdate()` calls from `processBlock()`, `setNonRealtime()`, or `parameterChanged()`; message-thread `juce::Timer` polls lock-free atomics for latency and Level-Match completion; `prepared_` and per-config latencies are lock-free; `setNonRealtime()` updates latency safely; `getTailLengthSeconds()` returns `5.0`.
- [x] `Level-Match` uses release/acquire `levelMatchReadyGen_` (eliminating re-arm/cancel TOCTOU races), computes trim against current Output, rejects silence (`< -70 LUFS`), and wraps Output writes in an Undo transaction and host change gestures.
- [x] `RotaryKnob` drags upward to increase and downward to decrease; `MeshValueFormat.h` calls `mesh_dsp::ballisticsFor()` (eliminating linear-vs-log drift); `ChannelBank` VAR Attack/Release sliders route through `Control Gang` with matched companion begin/end gestures; mono mode disables Ch2 clicks (`setInterceptsMouseClicks(false, false)`) and preserves `0.38f` alpha across True Bypass toggles.
- [x] `TelemetryPanel` and `SidechainPlot` query `mesh_dsp`'s real curve/magnitude helpers and `MeshEngine::MeterSnapshot` (zeroing GR during bypass/listen, mono-safe, sanitized RMS); top bar supports right-click scale presets (`75%..200%`); `MeshLookAndFeel` draws unipolar sliders from left edge; the 3 hardcoded hex literals move to `MeshPalette.h`; `ParameterLayout.cpp` reuses `mesh_dsp/params.h` bounds and shared `kStateType`/`kStateVersion`.
- [x] `AGENTS.md` stale lines (`pluginval v1.0.4`, `plugin/src/ui/*.h *.cpp` in `clang-format`), Ticket 05's broken ADR link, Ticket 03's stale heading, and ticket `Status:` headers are updated.
- [x] Unhappy path handled: repeated save/reload/A-B cycles stay bounded in size; crafted `NaN` XML params and corrupt `slotA`/`slotB` fall back safely without poisoning audio.
- [x] Tests cover each item above (written test-first) and the full release CTest + `pluginval` strictness-10 suite passes (31/31 plugin cases, 17/17 CTest).

## Notes

- Files: `plugin/src/*.{h,cpp}`, `plugin/src/ui/*.{h,cpp}`, `tests/plugin/plugin_tests.cpp`, `AGENTS.md`, `docs/tickets/v1-varimu-leveler/*.md`.
- Test seam: `mesh_plugin_tests`, `pluginval` v1.0.4 strictness 10, CTest.
