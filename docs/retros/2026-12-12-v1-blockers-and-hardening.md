# Retro: v1 Variable-Mu Leveler Review, Blockers, and Hardening (Tickets 01–13)

Date: 2026-12-12  
Scope: Post-Ticket-09 Shipwright audit and remediation (`fix/ticket-10-dsp-blockers`, `fix/ticket-13-hardening-and-polish`)

## Facts

- **Tickets reviewed:** Tickets 01–09 (all marked complete on `main`, with Ticket 05's default-color CPU box left open at `1.935%` vs `<= 1.0%` target and Ticket 09's manual live DAW smoke test pending).
- **Findings surfaced by 4-axis audit:** 11 Blockers, 16 Should-Fix, and 10 Consider/Polish items across DSP correctness, JUCE audio-thread/state safety, UI ergonomics, and tool/script hardening.
- **Remediation landed:** Cut and completed Tickets 10 (DSP blockers + spec alignment), 11 (plugin state, PreSonus IID, audio-thread safety, UI blockers), 12 (`THD/Color = 100%` SSE2 CPU optimization down to `0.925%` real time), and 13 (WAV parser bounds, cached `pluginval.exe` SHA-256 verification, Drawer/monitoring preset preservation + single-step Undo, directional A/B copy, M/S & Mono telemetry, idle 60 Hz timer efficiency, editor trademark scan, `DESIGN.md` sync).
- **Independent reviews:** Two independent Shipwright `review-change` + `security-pass` passes caught 4 real bugs on Tickets 10–12 (`Mix 1 -> 0` bypass jump, Level-Match cancel/re-arm TOCTOU race, external sidechain IIR NaN poisoning before upsample, `sanitizeStateTree` missing `"+nan"`/missing `value`) and 3 concrete issues on Ticket 13 (stale Drawer latency cache before `prepareToPlay()`, `loadPresetState()` firing gestures on unchanged params, undisposed `SHA256` handle in `run-pluginval.ps1`).
- **Verification:** Both Release and Debug full CTest suites pass `17/17` (including `mesh_dsp_tests`, `mesh_plugin_tests`, `mesh_analysis_report` `11/11 ok`, and `mesh_pluginval` strictness 10). Manual live DAW smoke test (`docs/handoffs/2026-12-11-ticket-09-daw-smoke.md`) remains for human verification.

## 1. What worked

- **4-axis parallel review + independent `review-change` / `security-pass`:** Splitting Spec, Structure, Failure/Concurrency, and Standards across independent auditors exposed silent spec drifts (default stereo dropping Ch2, float32 release latch at high sample rates, Windows `COM_COMPATIBLE` IID byte order, recursive A/B XML growth) that unit tests written by the original author had missed.
- **Real-artifact verification gates:** Making `tools/analysis/analyze.py` measure the real `VarMuCell` and closed-loop Auto Gain (turning `baseline` metrics into `ok`/`fail` gates) and turning the `1.0%` default-color CPU target into a hard Release CTest gate in `bench_tests.cpp` caught regressions immediately.
- **Zero-JUCE `mesh_dsp` boundary:** Keeping all DSP math (`VarMuCell::staticOutputDb`, `SidechainEq::magnitudeDb`, `ballisticsFor`) in `mesh_dsp` let both `TelemetryPanel`/`SidechainPlot`/`MeshValueFormat` and `mesh_dsp_tests` share one source of truth with no duplicated curves.

## 2. What slowed us down

- **Asymmetric coverage on original tickets (missing test cases):** Several critical invariants lacked direct assertions (e.g., Ch2 non-zero stereo gain reduction under default `detectorLink = 100%`, repeated A/B save/reload XML size bound, `Undo` after `loadPresetState`, and Windows COM byte order on `PreSonus::IGainReductionInfo`).
- **Hidden JUCE API side effects:** Calling `apvts_.replaceState()` inside `loadPresetState()` silently cleared `UndoManager` history, and calling `triggerAsyncUpdate()` from `processBlock()` violated the lock-free audio-thread rule via Win32 message posting.
- **Transient float precision / approximation mismatch:** Mixing a 257-point LUT `fastTanh` with an SSE2 Padé `fastTanh4` in the output stage introduced a `~1e-5` DC offset on silence, breaking silence-decay tests until both paths used the same approximation.

## 3. What surprised us

- **Float32 one-pole latch at 384 kHz–1.536 MHz:** At 8x oversampling of 192 kHz (`1.536 MHz`), a 2 s release pole's float32 `1 - a` rounds so coarsely that decay stalls above epsilon; promoting `TimingNetwork::OnePole` state to `double` solved it cleanly with negligible CPU cost.
- **How much CPU headroom SSE2 stereo-pair vectorization unlocked:** Processing `{L, R}` pairs and 4-sample `fastTanh4` batches cut default `THD/Color = 100%` stereo 2x CPU from `1.935%` to `0.925%` real time while keeping 4x aliasing at `-99.1 dBFS`.

## 4. What we will change (max 3)

1. **Require independent `review-change` + `security-pass` before marking any ticket `done` (Owner: all agents / `AGENTS.md`).** Every non-trivial fix batch caught real edge-case bugs in independent review that the implementing pass overlooked.
2. **Never use `apvts_.replaceState()` for user-facing preset loads or call `triggerAsyncUpdate()` from audio/parameter callbacks (Owner: `plugin/` maintainers / `AGENTS.md` Lessons).** Update non-preserved parameters in-place under one `UndoManager` transaction (skipping unchanged normalized values), and bridge audio-to-UI state via lock-free atomics polled on a message-thread `juce::Timer`.
3. **Keep `mesh_dsp` as the single mathematical source of truth for UI plots, readouts, and `analyze.py` (Owner: DSP + UI maintainers / `AGENTS.md` Lessons).** Any curve, frequency response, or ballistics formula displayed in `plugin/src/ui/` must call a pure helper in `mesh_dsp` rather than re-approximating it in UI code.
