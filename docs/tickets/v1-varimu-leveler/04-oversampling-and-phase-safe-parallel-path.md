# 04: Implement Min-Phase IIR and Linear-Phase FIR oversampling with in-domain Mix, Delta, and latency reporting

Status: done
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#3-phase-safe-parallel-mix-auto-gain-level-match-true-bypass-and-delta)
Blocked by: 01
Size: medium

## Goal

Build the pre-allocated Off/2x/4x/8x oversampling engine supporting Minimum-Phase polyphase IIR and Linear-Phase FIR filters with in-domain parallel Mix and Delta so parallel blending has zero comb filtering and latency is reported honestly.

## Done when

- [x] `prepare(sampleRate, maxBlockSize)` pre-allocates all filter states and oversampled scratch buffers up to 8x for both Min-Phase IIR and Linear-Phase FIR modes, with zero allocations during `process()`.
- [x] Dry signal `dry_os` is tapped immediately after the input upsampler; Mix (`mix * wet_os + (1 - mix) * dry_os`) and Delta (`wet_os - dry_os`) execute inside the oversampled domain before the single shared downsampler.
- [x] Given Mix = 50%, 0 dB GR, and THD/Color = 0% across 2x, 4x, and 8x in both Min-Phase and Linear-Phase modes, broadband sweep magnitude ripple across 20 Hz to 20 kHz (at 48 kHz) stays within +/- 0.1 dB.
- [x] Given Delta enabled with 0 dB GR and THD/Color = 0% in any oversampling/phase mode, broadband pink noise nulls below -110 dBFS.
- [x] Given Mix = 0% or True Bypass enabled in any oversampling/phase mode, dry audio routes through an integer delay matching `getLatencySamples()` and latency-compensated output nulls below -120 dBFS.
- [x] `getLatencySamples()` reports exactly 0 samples for OS = Off, exact FIR half-order integer tap delay (<= 2 ms, i.e., <= 96 samples at 48 kHz for 2x and 4x) for Linear-Phase, and rounded 1 kHz passband group delay matching measured delay within +/- 1 sample for Min-Phase.
- [x] Unhappy path handled: switching Live Oversampling or Phase Mode mid-stream crossfades cleanly (~10 ms) with no pops, NaNs, or audio-thread heap allocations.
- [x] Tests cover each item above in `mesh_dsp_tests` and `analyze.py`, and the full check suite passes.

## Notes

- Files touched: `dsp/include/mesh_dsp/oversampler.h`, `dsp/src/oversampler.cpp`, `dsp/src/mesh_engine.cpp`, `dsp/src/var_mu_cell.cpp`, `tests/dsp/oversampler_tests.cpp`, `tests/dsp/engine_oversampling_tests.cpp`, `tests/render/main.cpp`, `tools/analysis/analyze.py`.
- Test seam: `mesh_dsp_tests` + `mesh_render` + `tools/analysis/analyze.py`.
- Can run in parallel with Tickets 02 and 03 against the `IGainCell` passthrough stub.

## Progress (2026-12-06)

- Linear phase is a single-stage Kaiser-windowed (beta 10, 32 base-sample
  half-delay) polyphase FIR. Min phase is a cascade of elliptic biquads run at
  the oversampled rate (order 12/13, 0.01 dB passband, 100 dB stopband); it is
  minimum-phase and low-latency, though not the allpass polyphase form in the
  original design sketch.
- `MeshEngine` pre-builds all eight factor/phase combinations in `prepare()`,
  runs the cell at the oversampled rate, taps `dry_os` after the upsampler, and
  does Mix/Delta in-domain. Mix = 0 / True Bypass use an exact integer-delay
  dry path. Live configuration changes crossfade over ~10 ms from the last
  output sample through the delayed dry and into the new wet path.
- Evidence: 77 C++ cases, 15/15 CTest in debug and release. Analyze report:
  ripple 0.025 dB, Delta -159 dBFS absolute, bypass null -178.9 dB relative,
  aliasing -141 dBFS, step 0.208 ms, frequency response 0.008 dB.
- Known limitation: the Time Constant table is authoritative at the spec's 2x
  (96 kHz) point. At 4x/8x the closed-loop attack is ~29%/36% slow; this is
  bounded by `tests/dsp/ballistics_tests.cpp` and assigned to the offline
  render-mode work in tickets 07/08.
