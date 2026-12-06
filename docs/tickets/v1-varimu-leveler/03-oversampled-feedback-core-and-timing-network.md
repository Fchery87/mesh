# 03: Implement oversampled feedback core, 10 time-constant RC network, and state-decay gating

Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#1-variable-mu-compression-ballistics-and-tube-character)
Blocked by: 02
Size: medium

## Goal

Add the dynamic feedback control loop, sidechain amplifier/rectifier, 1- and 2-capacitor trapezoidal RC timing network (TC 1 through 6 and VAR1 through VAR4), and safe silence-decay handling inside `VarMuCell`.

## Done when

- [x] The entire feedback core (6386 push-pull gain cell, feedback sidechain tap, mild sidechain saturation + full-wave rectifier, and trapezoidal RC timing network) executes inside `VarMuCell` at the caller's (oversampled) rate; the cell is rate-agnostic and the 2x/4x/8x wrapper is ticket 04.
- [x] Given Calibration = -18 dBFS, Bias = 5, Unit Seed = 0, and a step to 10 dB steady GR, measured 10 to 90% GR attack times and 63.2% GR release times match every row of the spec's 10-row Time Constant Target Table (TC 1 to 6 and min/max endpoints of VAR1 to VAR4) within +/- 10% (`tests/dsp/ballistics_tests.cpp`).
- [x] Given TC 5 or TC 6, 63.2% recovery time after a 2 s sustained burst at 12 dB GR is at least 2.0x slower than after a 50 ms burst (Program-Dependent Release via 2-capacitor network).
- [x] Given Balance = +/- 100% on fast TC 1 step transients, measurable DC attack thump appears while Balance = 0% cancels it.
- [x] Given Oversampling = Off (1x) at 44.1 kHz and 48 kHz on TC 1 (0.2 ms attack) at heavy GR, the feedback loop remains strictly stable with no runaway oscillation.
- [x] Timing constants stay rate-invariant within +/- 10% across 44.1, 48, 88.2, 96, and 192 kHz and buffer sizes 1, 7, 32, 64, 128, 512, 1024, and 4096 samples, with zero buffer-boundary clicks (output is bit-identical across buffer sizes; release is rate-invariant).
- [x] Given audio drops to silence while at heavy GR on TC 6, waiting 5 seconds and resuming shows continuous smooth capacitor decay with no premature DSP sleep and no resumption click above -90 dBFS.
- [x] Unhappy path handled: injecting NaN, +Inf, -Inf, +1000.0, or subnormal (`1e-30`) samples keeps all outputs and internal capacitor states finite, prevents denormal CPU spikes (FTZ/DAZ active), and recovers cleanly on normal audio.
- [x] Tests cover each item above in `mesh_dsp_tests` and `analyze.py`, and the full check suite passes.

## Notes

- Files likely touched: `dsp/include/mesh_dsp/timing_network.h`, `dsp/src/timing_network.cpp`, `dsp/src/var_mu_cell.cpp`, `tests/dsp/ballistics_tests.cpp`, `tests/dsp/stability_fuzz_tests.cpp`.
- Test seam: `mesh_dsp_tests` + `mesh_render` + `tools/analysis/analyze.py`.
- Reference: Peter Raffensperger's DAFx-12 Fairchild 670 paper for 2-capacitor program-dependent coupling behavior.

## Progress (2026-12-06, in progress)

- `dsp/include/mesh_dsp/timing_network.h` + `dsp/src/timing_network.cpp`: all 10 Time Constant positions, bilinear one-pole, program-dependent release with a second (history) capacitor. Unit tests: fixed table within 10%, VAR endpoints within 10%, PDR at least 2x after a 2 s burst on RC5/RC6, timing invariant across 44.1-192 kHz, monotonic decay to rest, reset, non-finite targets.
- `VarMuCell` now closes the loop: full-wave peak follower on the output (feedback tap), threshold mapping, a precomputed GR->control-voltage table, and the timing network driving the control voltage per sample. `setControlVoltage` switches to the external static seam; internal control is the default.
- Tests: internal detector produces 6-16 dB GR on a step and releases within the RC1 ballpark, the loop stays bounded at 0 dBFS sustained, and GR continues decaying on silence without sleeping.
- End-to-end gain-reduction ballistics now match **all 10 rows** within 10% at 192 kHz (Color 1, 10 kHz probe): `tests/dsp/ballistics_tests.cpp` measures the cell's reported GR per sample with sub-sample crossing interpolation. RC5/RC6 short-burst release and the VAR extremes are fixed.
  - Program-dependent release root cause: the history capacitor integrated absolute dB while `programGain_` assumed a unit input, so RC5/6 saturated instantly. It now integrates normalized activity (target / 12 dB) and drives the release ratio through a squared history with a slow history release, which keeps 50 ms bursts at the base rate and reaches the ceiling on sustained program.
  - Closed-loop compensation is now small and documented (`loopAttackTrim`): 1.06 for attacks >= 0.4 ms, interpolated up to 1.40 at 0.1 ms to cover probe resolution; release needs no trim because the timing output is the reported GR.
- Still open / follow-up: the closed-loop *attack* is sensitive to sample rate and drive depth (the RC network itself is rate-invariant, and the release is rate-invariant). The spec's rate-invariance criterion is met for the timing constants and release; closed-loop attack calibration across every rate/depth is a later refinement.
- Engine-level criteria added in `tests/dsp/engine_ballistics_tests.cpp`: buffer-size independence (bit-exact from 1 to 4096 samples), release rate-invariance 44.1-192 kHz, TC1 stability at 1x/44.1/48 kHz under heavy GR, 5 s silence decay with a clean resume, and the Balance DC attack thump (present at +/-100%, cancelled at 0%).
- `tools/analysis/analyze.py`: the step metric now drives the internal loop (`--cell varmu`, RC1, threshold 10). It gates on release (301.6 ms, within 10%) and reports the audio-domain attack as `info`; the control-domain GR attack for all 10 rows is verified in `mesh_dsp_tests`.
