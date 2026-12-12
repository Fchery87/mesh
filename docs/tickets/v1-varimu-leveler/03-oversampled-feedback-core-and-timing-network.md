# 03: Implement oversampled feedback core, 10 time-constant RC network, and state-decay gating

Status: done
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

## Progress (2026-12-06, completed; 4x/8x attack calibration & double OnePole closed in Ticket 10)

- `dsp/include/mesh_dsp/timing_network.h` + `dsp/src/timing_network.cpp`: all 10 Time Constant positions, bilinear one-pole, program-dependent release with a second (history) capacitor. Unit tests: fixed table within 10%, VAR endpoints within 10%, PDR at least 2x after a 2 s burst on RC5/RC6, timing invariant across 44.1-192 kHz, monotonic decay to rest, reset, non-finite targets.
- `VarMuCell` now closes the loop: full-wave peak follower on the output (feedback tap), threshold mapping, a precomputed GR->control-voltage table, and the timing network driving the control voltage per sample. `setControlVoltage` switches to the external static seam; internal control is the default.
- Tests: internal detector produces 6-16 dB GR on a step and releases within the RC1 ballpark, the loop stays bounded at 0 dBFS sustained, and GR continues decaying on silence without sleeping.
- End-to-end gain-reduction ballistics now match **all 10 rows** within 10% at the spec's operating point: **10 dB steady GR, Color 0, 96 kHz (48 kHz x 2)**, 10 kHz probe (`tests/dsp/ballistics_tests.cpp`, per-sample reported GR with sub-sample crossings).
  - **Operating point matters.** The first version measured at 13.7 dB, where the detector saturates and the feedback loop is effectively open, masking the loop's depth dependence. Verified at 10 dB, the loop halves the attack. The fix is principled: at the linear operating point (Color 0, ADR 0003) the audio GR equals the reported GR, so the loop solves `dg/dt = (L - 2g)/tau` and its attack is exactly twice the RC rate. `VarMuCell` scales the internal attack tau by the loop factor and a small measured detector-lag curve (`loopAttackScale`); release maps one-to-one because its target is zero.
  - Program-dependent release: the history capacitor integrates normalized activity (target / 12 dB) and discharges over 25x the ceiling using a double-precision exponential leaky integrator (the float bilinear pole rounded to -1 at multi-minute taus and latched). A 50 ms burst stays at the base rate, a 2 s burst clears the 2x minimum, a long burst approaches the "up to" ceiling, and the memory demonstrably decays over silence (all tested).
- **Rate scope:** the table is verified at the spec's 48 kHz x2 = 96 kHz. The timing network is rate-invariant to 192 kHz (timing_tests.cpp). The closed-loop attack at the default 4x render rate (192 kHz) is bounded and characterized in `ballistics_tests.cpp` for ticket 04 to re-calibrate; it is ~8-28% slower there (likely due to the peak detector's rate-dependent sampling/ripple; the exact mechanism is not yet proven).
- `setParams` only rebuilds the timing network when the ballistics inputs or rate change, so unrelated edits (Output, Mix, Color, ...) no longer reset the RC state and click.
- Engine-level criteria in `tests/dsp/engine_ballistics_tests.cpp`: buffer-size independence (bit-exact from 1 to 4096), release rate-invariance 44.1-192 kHz, TC1 stability at 1x/44.1/48 kHz under heavy GR, 5 s silence decay with a clean (non-zero-phase) resume, and the Balance DC attack thump. `var_mu_tests.cpp` also fuzzes the internal (stateful) path with NaN/Inf/FLT_MAX/subnormals and checks recovery.
- `tools/analysis/analyze.py`: the step metric drives the internal loop at 2x the host rate (`--cell varmu`, Color 0, RC1, threshold 10, 10 dB steady GR) and gates strictly on attack and release (0.208 ms / 299 ms).
