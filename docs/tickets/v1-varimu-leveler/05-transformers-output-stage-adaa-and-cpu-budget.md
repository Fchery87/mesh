# 05: Add input/output transformers, tube output stage with sag, ADAA check, and CPU budget verification

Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#4-oversampling-aliasing-determinism-and-cpu-budget)
Blocked by: 03, 04
Size: medium

## Goal

Complete the analog tone chain (input transformer, `VarMuCell`, asymmetric tube output stage with slow bias sag, output transformer) inside the oversampled path, evaluate ADAA on memoryless sub-stages, and verify aliasing, frequency response, and CPU targets.

## Done when

- [ ] Input and output transformers implement linear band-limiting and LF-weighted core saturation (scaled by `THD/Color`, bypassed cleanly at `0%`), and the tube output stage implements asymmetric soft clipping with slow bias sag (also scaled by `THD/Color`).
- [ ] Given Input = 0 dB, Threshold = 0 (0 dB GR), THD/Color = 100%, and Unit Seed = 0, a -18 dBFS sine sweep stays within +0 / -0.5 dB across 20 Hz to 20 kHz at 48 kHz and 20 Hz to 18 kHz at 44.1 kHz.
- [ ] Given a 10 kHz sine at -6 dBFS driven to 15 dB GR at 4x oversampling (48 kHz base rate), all aliased components in 20 Hz to 20 kHz stay below -90 dBFS.
- [ ] Phase 0 ADAA experiment (1st/2nd-order ADAA on transformer/output nonlinearities at 2x vs 4x) is measured with `analyze.py` and the outcome is recorded in a short note (kept if it improves aliasing/CPU ratio, dropped otherwise).
- [ ] Given 8 dB GR active with Delta enabled, output isolates the removed dynamic content and added tube/transformer coloration cleanly.
- [ ] Silent-input sleep gating verifies transformer states and output bias sag have also decayed within `1e-4` of rest before sleeping.
- [ ] SIMD stereo processing (SSE2/AVX2 on Windows x64) keeps release-build CPU usage at or below 1.0% of real time (median of 10 runs after warmup on 10 s stereo 48 kHz audio at 2x Min-Phase, 100% Mix, 6 dB steady GR).
- [ ] Unhappy path handled: extreme +24 dBFS bursts into the transformer/output stage saturate smoothly without latch-up, DC runaway, or non-finite values.
- [ ] Tests and benchmarks cover each item above, and the full check suite passes.

## Notes

- Files likely touched: `dsp/include/mesh_dsp/transformer.h`, `dsp/include/mesh_dsp/output_stage.h`, `dsp/src/transformer.cpp`, `dsp/src/output_stage.cpp`, `dsp/src/mesh_engine.cpp`, `tests/dsp/tone_and_bench_tests.cpp`.
- Test seam: `mesh_dsp_tests` (including release benchmark) + `mesh_render` + `tools/analysis/analyze.py`.
