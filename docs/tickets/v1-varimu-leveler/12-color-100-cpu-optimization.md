# 12: Optimize Color-100% DSP path to meet <= 1.0% real-time CPU budget

Status: done
Branch: fix/ticket-10-dsp-blockers
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#4-oversampling-aliasing-determinism-and-cpu-budget)
Blocked by: 10
Size: medium

## Goal

Close Ticket 05's remaining unchecked acceptance criterion by optimizing the oversampled stereo tone chain and gain cell (SSE2 stereo-pair vectorization and cache-friendly table layout) so default `THD/Color = 100%` stays at or below 1.0% real-time CPU at 48 kHz / 2x Min-Phase / 100% Mix / 6 dB steady GR.

## Done when

- [x] Release-build benchmark (`tests/dsp/bench_tests.cpp`) measures median of 10 runs after warmup on 10 s stereo 48 kHz audio at 2x Min-Phase, 100% Mix, **THD/Color = 100%**, and steady GR at `<= 1.0%` of real time (`~0.925%` measured; down from `1.935%`).
- [x] All DSP audio quality gates stay green: frequency response (`0.268 dB`, limit `+0 / -0.5 dB`), 4x 15 dB GR aliasing (`-99.1 dBFS` / `-103.7 dBFS` in `analyze.py`, limit `<= -90 dBFS`), parallel ripple (`0.021 dB`, limit `+/- 0.1 dB`), Delta null (`-182 dB`, limit `<= -110 dBFS`), bypass null (`-178.9 dB`, limit `<= -120 dBFS`), bit-identical determinism, and all 10 Time Constant rows.
- [x] Ticket 05's CPU checkbox is updated with verified release benchmark evidence.
- [x] Full release CTest + `pluginval` suite passes (17/17).

## Notes

- Files: `dsp/include/mesh_dsp/{fast_math,koren_curve,timing_network}.h`, `dsp/src/{koren_curve,transformer,output_stage,var_mu_cell,mesh_engine}.cpp`, `tests/dsp/bench_tests.cpp`.
- Test seam: `mesh_dsp_tests` (release benchmark) + `tools/analysis/analyze.py`.
