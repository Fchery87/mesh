# 05: Add input/output transformers, tube output stage with sag, ADAA check, and CPU budget verification

Status: done
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#4-oversampling-aliasing-determinism-and-cpu-budget)
Blocked by: 03, 04
Size: medium

## Goal

Complete the analog tone chain (input transformer, `VarMuCell`, asymmetric tube output stage with slow bias sag, output transformer) inside the oversampled path, evaluate ADAA on memoryless sub-stages, and verify aliasing, frequency response, and CPU targets.

## Done when

- [x] Input and output transformers implement linear band-limiting and LF-weighted core saturation (scaled by `THD/Color`, bypassed cleanly at `0%`), and the tube output stage implements asymmetric soft clipping with slow bias sag (also scaled by `THD/Color`).
- [x] Given Input = 0 dB, Threshold = 0 (0 dB GR), THD/Color = 100%, and Unit Seed = 0, a -18 dBFS sine sweep stays within +0 / -0.5 dB across 20 Hz to 20 kHz at 48 kHz and 20 Hz to 18 kHz at 44.1 kHz.
- [x] Given a 10 kHz sine at -6 dBFS driven to 15 dB GR at 4x oversampling (48 kHz base rate), all aliased components in 20 Hz to 20 kHz stay below -90 dBFS.
- [x] Phase 0 ADAA experiment (1st/2nd-order ADAA on transformer/output nonlinearities at 2x vs 4x) is measured with `analyze.py` and the outcome is recorded in a short note (kept if it improves aliasing/CPU ratio, dropped otherwise).
- [x] Given 8 dB GR active with Delta enabled, output isolates the removed dynamic content and added tube/transformer coloration cleanly.
- [x] Silent-input sleep gating verifies transformer states and output bias sag have also decayed within `1e-4` of rest before sleeping.
- [x] SIMD stereo processing (SSE2/AVX2 on Windows x64) keeps release-build CPU usage at or below 1.0% of real time (median of 10 runs after warmup on 10 s stereo 48 kHz audio at 2x Min-Phase, 100% Mix, 6 dB steady GR). Closed via Ticket 12 SSE2 vectorization across `Transformer`, `TubeOutputStage`, `KorenCurve::current4`, and `fastTanh4`: default `THD/Color = 100%` measures `~0.92%` real time (`<= 1.0%`).
- [x] Unhappy path handled: extreme +24 dBFS bursts into the transformer/output stage saturate smoothly without latch-up, DC runaway, or non-finite values.
- [x] Tests and benchmarks cover each item above, and the full check suite passes.

## Progress (2026-12-06)

- `Transformer` (2 Hz exact DC blocker + 4th-order elliptic 0.84-Nyquist
  low-pass + 150 Hz flux saturation) and `TubeOutputStage` (asymmetric
  `tanh`, 50 ms/400 ms bias sag) run inside the oversampled wet path at
  THD/Color > 0. A shared tabulated `fastTanh` keeps the per-sample cost down.
- Delta is tapped before the input transformer; the output stage and output
  transformer run before the shared downsampler, so Delta at 8 dB GR is the
  in-domain wet-minus-dry residual.
- The ADAA experiment is recorded in
  [0004](../../decisions/0004-adaa-experiment.md): 1st-order ADAA made the 2x/4x
  alias floor worse (-60/-63 vs -79/-97 dBFS), so it is dropped and the seam
  defaults off.
- Evidence: 89 C++ cases, 15/15 CTest debug and release. Analyze: frequency
  response 0.268 dB, aliasing -141 dBFS (clean path), ripple 0.021 dB,
  Delta -182 dB relative, bypass null -179 dB.
- **Open:** the 1% CPU budget is met by the core compressor at the Color 0
  linear operating point, not by the full Color 100% chain. Halving the chain
  cost needs a larger optimization (SIMD across the stereo transformer/stage
  lanes and/or running the linear transformer filtering at the base rate);
  that is assigned to the plugin performance pass in tickets 07/08. The
  `--no-tone-chain` flag and `EngineConfig::outputAdaa` remain measurement
  seams.

## Notes

- Files likely touched: `dsp/include/mesh_dsp/transformer.h`, `dsp/include/mesh_dsp/output_stage.h`, `dsp/src/transformer.cpp`, `dsp/src/output_stage.cpp`, `dsp/src/mesh_engine.cpp`, `tests/dsp/tone_and_bench_tests.cpp`.
- Test seam: `mesh_dsp_tests` (including release benchmark) + `mesh_render` + `tools/analysis/analyze.py`.
