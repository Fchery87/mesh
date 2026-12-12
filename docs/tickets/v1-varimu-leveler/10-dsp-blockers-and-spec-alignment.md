# 10: Resolve DSP blockers, audio-thread safety, and spec/analysis gaps

Status: done
Branch: fix/ticket-10-dsp-blockers
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md)
Blocked by: 06
Size: medium

## Goal

Fix all DSP correctness blockers, audio-thread safety violations, spec mismatches, and analysis-rig coverage gaps identified in the post-Ticket-09 Shipwright review so `mesh_dsp` matches the v1 spec end to end.

## Done when

- [x] Default stereo `singleDetector` path tracks `max(|L|, |R|)` (Right/Side-only signal compresses cleanly) and keeps Ch2 smoothers and timing state synchronized when lowering Detector Link or unganging.
- [x] Sidechain HPF and Sidechain Tilt advance smoothly per block inside `VarMuCell::process()` (never stuck at 15% when `setParams()` runs only on dirty blocks) and snap cleanly on `prepare()` / `reset()`.
- [x] True Bypass and `Mix = 0%` tap raw pre-`inputGain_` audio so latency-compensated output nulls below `-120 dBFS` even when `Input != 0 dB`; `Sidechain Listen` works at `Mix = 0%`; `Mix -> 0%` ramps smoothly without an abrupt `Output` gain step; `bypassDelay_` stays warm on live crossfades; `sidechainOversamplers_` resets on OS/Phase switch; `MeshEngine::prepare(rate, 0)` clamps `maxBlockSize_ >= 1`; external sidechain is sanitized before upsampling.
- [x] `TimingNetwork::OnePole` uses `double` coefficients and state so long releases (VAR4 9.6 s, RC5 10 s, RC6 25 s) never latch at `-1.0f` at 384 kHz–1.536 MHz; `isAtRest()` includes PDR `historyState_`, `sidechainOversamplers_`, and `autoGainSmooth_`.
- [x] `fastTanh()` / `fastTanh4()` and `fastLogCosh()` guard non-finite inputs and clamp table indices `<= kSize - 2` (no OOB read at `nextafter(8.0f, 0.0f)` or `NaN`); `TubeOutputStage` hoists `if (adaa_)` out of the per-sample loop.
- [x] `VarMuCell::setParams()` caches `idealCurve_` once, guards `controlTable_` rebuilds on actual `bias`/`unitSeed` changes, and avoids per-sample `idealCurve_.slope()` lookups when Bias is steady.
- [x] Spec alignment:
  - Closed-loop Bias sweep (0 / 5 / 10) monotonically lowers onset threshold, softens knee, and steepens high-level ratio while keeping unity rest gain.
  - Calibration (-24 to -10 dBFS) acts as a zero-sum operating reference (unity rest gain at 0 dB GR and Delta null preserved while shifting analog drive/THD and detector threshold).
  - Auto Gain computes static analytical makeup from parameters (smoothed only on parameter changes, zero live RMS gain pumping on 100 ms transient bursts) and holds `-18 dBFS` pink noise at 6 dB GR within `+/- 1.5 dB` (`+0.149 dB` measured).
  - Sidechain Listen in Internal Feedback mode monitors pre-GR conditioned key with zero GR.
  - BS.1770 K-weighting computes bilinear biquad coefficients for the active sample rate (44.1–192 kHz).
  - Closed-loop attack stays within `+/- 10%` across 2x, 4x, and 8x oversampling (96–384 kHz).
- [x] `MeshEngine` exposes a sanitized, mono-safe, bypass/listen-aware `MeterSnapshot` plus pure `VarMuCell::staticOutputDb()` and `SidechainEq::magnitudeDb()` query helpers for the UI; unused host-only fields (`controlGang`, `calibrationLocked`, `renderOversampling`) are removed from `params.h` and `kSidechainHpfMinHz` / `kUnitSeedMax` are defined once in `params.h`.
- [x] `tools/analysis/analyze.py` runs real-cell `Static GR curve` (`ok`, not `baseline`), tests 15 dB GR full-chain aliasing (`-103.7 dBFS <= -90 dBFS` at 4x), and tests closed-loop Auto Gain (`+0.15 dB`); all 10 Time Constant rows + 192/384 kHz rate invariance are verified in `tests/dsp/ballistics_tests.cpp` and RC1 audio-domain ratio in `analyze.py`; zipper-noise C++ tests cover all 12 automatable parameters (including `Mix 1 -> 0` with non-zero Output and smoothed `THD/Color`).
- [x] Unhappy path handled: `NaN`/`Inf` in `inputDb`, `outputDb`, `mix`, `thdColor`, `fastTanh`, or external sidechain never poisons smoothers/IIR oversamplers or crashes; `prepare(rate, 0)` never overflows.
- [x] Tests cover each item above (written test-first) and the full release check suite passes (17/17 CTest, 114/114 DSP cases, 11/11 `analyze.py` `ok`).

## Notes

- Files: `dsp/include/mesh_dsp/*.h`, `dsp/src/*.cpp`, `tests/dsp/*.cpp`, `tests/render/main.cpp`, `tools/analysis/analyze.py`.
- Test seam: `mesh_dsp_tests`, `mesh_render`, `tools/analysis/analyze.py`.
