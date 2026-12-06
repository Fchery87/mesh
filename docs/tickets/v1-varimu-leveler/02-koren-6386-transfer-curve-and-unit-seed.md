# 02: Implement Koren 6386 push-pull transfer curve, Balance mismatch, and Unit Seed

Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#1-variable-mu-compression-ballistics-and-tube-character)
Blocked by: 01
Size: medium

## Goal

Build the static nonlinear 6386 remote-cutoff triode push-pull gain stage inside `VarMuCell` so gain reduction naturally drives rising harmonic distortion, Bias shifts knee and ratio, Balance controls even harmonics, and Unit Seed produces deterministic hardware tolerances.

## Done when

- [ ] A precomputed Koren 6386 plate-current transfer-curve lookup table (with transformer load line baked in and smooth cubic/Hermite interpolation) evaluates differential push-pull output `f(V_bias + v_in) - f(V_bias - v_in)` with zero transcendental calls in the inner sample loop.
- [ ] Given a 1 kHz sine driven to 2 dB, 6 dB, and 15 dB GR (THD/Color = 100%, Unit Seed = 0), measured THD increases strictly monotonically across all three depths.
- [ ] Given Bias swept across 0, 5, and 10 at fixed Input and Threshold (Unit Seed = 0), static input-vs-output curves show lower onset threshold, softer initial knee transition, and steeper high-level compression ratio as Bias increases.
- [ ] Given Unit Seed = 0 at 8 dB GR, Balance = 0% holds 2nd harmonic at least 20 dB below 3rd harmonic, while Balance = +/- 100% raises 2nd harmonic by at least +10 dB.
- [ ] `THD/Color = 0%` evaluates the local linear tangent slope around `V_bias` (preserving exact gain-reduction math with zero added harmonic distortion), `100%` is nominal modeled behavior, and `200%` scales harmonic drive smoothly without clipping glitches.
- [ ] `Calibration` (-24 to -10 dBFS, default -18) shifts the digital-to-analog operating reference level cleanly.
- [ ] `Unit Seed = 0` yields ideal unperturbed curves; non-zero seeds (e.g., 101 vs 202) apply deterministic component tolerance offsets producing repeatable differences within +/- 0.3 dB GR and +/- 1.5 dB harmonic balance, and identical seeds produce bit-identical renders.
- [ ] Unhappy path handled: extreme grid overdrive (+24 dBFS input or extreme Bias/Balance) clamps smoothly inside table bounds without NaN, Inf, or wraparound artifacts.
- [ ] Tests cover each item above in `mesh_dsp_tests` and `analyze.py`, and the full check suite passes.

## Notes

- Files likely touched: `dsp/include/mesh_dsp/var_mu_cell.h`, `dsp/src/koren_6386_table.cpp`, `dsp/src/var_mu_cell.cpp`, `tests/dsp/var_mu_static_tests.cpp`.
- Test seam: `mesh_dsp_tests` + `mesh_render` + `tools/analysis/analyze.py`.
- Keep all DSP processing stereo-pair friendly (`IGainCell`) so SIMD optimization in Ticket 05 slots in cleanly.
