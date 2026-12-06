# 04: Implement Min-Phase IIR and Linear-Phase FIR oversampling with in-domain Mix, Delta, and latency reporting

Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#3-phase-safe-parallel-mix-auto-gain-level-match-true-bypass-and-delta)
Blocked by: 01
Size: medium

## Goal

Build the pre-allocated Off/2x/4x/8x oversampling engine supporting Minimum-Phase polyphase IIR and Linear-Phase FIR filters with in-domain parallel Mix and Delta so parallel blending has zero comb filtering and latency is reported honestly.

## Done when

- [ ] `prepare(sampleRate, maxBlockSize)` pre-allocates all filter states and oversampled scratch buffers up to 8x for both Min-Phase IIR and Linear-Phase FIR modes, with zero allocations during `process()`.
- [ ] Dry signal `dry_os` is tapped immediately after the input upsampler; Mix (`mix * wet_os + (1 - mix) * dry_os`) and Delta (`wet_os - dry_os`) execute inside the oversampled domain before the single shared downsampler.
- [ ] Given Mix = 50%, 0 dB GR, and THD/Color = 0% across 2x, 4x, and 8x in both Min-Phase and Linear-Phase modes, broadband sweep magnitude ripple across 20 Hz to 20 kHz (at 48 kHz) stays within +/- 0.1 dB.
- [ ] Given Delta enabled with 0 dB GR and THD/Color = 0% in any oversampling/phase mode, broadband pink noise nulls below -110 dBFS.
- [ ] Given Mix = 0% or True Bypass enabled in any oversampling/phase mode, dry audio routes through an integer delay matching `getLatencySamples()` and latency-compensated output nulls below -120 dBFS.
- [ ] `getLatencySamples()` reports exactly 0 samples for OS = Off, exact FIR half-order integer tap delay (<= 2 ms, i.e., <= 96 samples at 48 kHz for 2x and 4x) for Linear-Phase, and rounded 1 kHz passband group delay matching measured delay within +/- 1 sample for Min-Phase.
- [ ] Unhappy path handled: switching Live Oversampling or Phase Mode mid-stream crossfades cleanly (~10 ms) with no pops, NaNs, or audio-thread heap allocations.
- [ ] Tests cover each item above in `mesh_dsp_tests` and `analyze.py`, and the full check suite passes.

## Notes

- Files likely touched: `dsp/include/mesh_dsp/oversampler.h`, `dsp/src/oversampler.cpp`, `dsp/src/mesh_engine.cpp`, `tests/dsp/oversampler_phase_tests.cpp`.
- Test seam: `mesh_dsp_tests` + `mesh_render` + `tools/analysis/analyze.py`.
- Can run in parallel with Tickets 02 and 03 against the `IGainCell` passthrough stub.
