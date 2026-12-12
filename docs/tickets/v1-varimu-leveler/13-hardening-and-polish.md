# 13: Hardening, preset/A-B safety, and Precision Slate UI polish

Status: done
Branch: fix/ticket-13-hardening-and-polish
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md)
UI Design: [DESIGN.md](../../DESIGN.md)
Blocked by: 10, 11
Size: small

## Goal

Close all remaining Consider / Hardening & Minor Polish items from the post-Ticket-09 Shipwright review: WAV parser bounds, cached `pluginval.exe` SHA-256 verification, Drawer/monitoring preservation across factory presets, directional A/B copy, M/S & Mono telemetry labels, unit-suffix inline entry, idle 60 Hz timer efficiency, editor trademark scan, and `DESIGN.md` sync.

## Done when

- [x] `tests/render/wav_io.cpp` rejects `sampleRate` outside `[8000, 384000]`, checks decoded float buffer size `<= kMaxAudioBytes` before allocation (blocking 2x PCM16 expansion), and computes WAV byte-rate in `uint64_t`; dead write-only `engineParametersSpecified` / `unappliedParametersSpecified` flags removed from `tests/render/main.cpp`.
- [x] `scripts/run-pluginval.ps1` verifies `pluginval.exe` SHA-256 on every invocation (including cached runs), re-extracts safely via staging directory on mismatch, enforces TLS 1.2 + `-UseBasicParsing` for PS 5.1, and validates `[ValidateRange(1, 10)]` on `$Strictness`.
- [x] `MeshAudioProcessor::loadPresetState()` preserves session quality/monitoring settings (`live_os`, `render_os`, `phase`, `bypass`, `delta`) inside a single Undo transaction; `copyAtoB()` copies the active slot into the inactive slot (so clicking `→` while Slot B is active copies B to A instead of no-op).
- [x] `TelemetryPanel` shows `M OUT` / `S OUT` in M/S mode and `MONO OUT` in Mono mode; `RotaryKnob` inline editor allows unit suffix characters (`dB`, `Hz`, `%`); `PluginEditor` draws the 1 px top-bar divider and avoids redundant idle 60 Hz string/latency churn; `docs/DESIGN.md` §8 syncs with actual `plugin/src/ui/` filenames.
- [x] `mesh_plugin_tests` scans `MeshAudioProcessorEditor` child labels/buttons/combos for forbidden trademarks and verifies preset Drawer preservation, directional A/B copy, and WAV parser rejection of out-of-range sample rates.
- [x] Full Release and Debug CTest + `pluginval` strictness-10 suites pass, and v1 retro is recorded in `docs/retros/`.

## Notes

- Files: `tests/render/wav_io.cpp`, `tests/render/main.cpp`, `scripts/run-pluginval.ps1`, `plugin/src/PluginProcessor.cpp`, `plugin/src/PluginEditor.{h,cpp}`, `plugin/src/ui/{TelemetryPanel.{h,cpp},RotaryKnob.cpp}`, `docs/DESIGN.md`, `tests/dsp/wav_io_tests.cpp`, `tests/plugin/plugin_tests.cpp`.
