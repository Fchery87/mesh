# 02: Implement Koren 6386 push-pull transfer curve, Balance mismatch, and Unit Seed

Status: done
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#1-variable-mu-compression-ballistics-and-tube-character)
Blocked by: 01
Size: medium

## Goal

Build the static nonlinear 6386 remote-cutoff triode push-pull gain stage inside `VarMuCell` so gain reduction naturally drives rising harmonic distortion, Bias shifts knee and ratio, Balance controls even harmonics, and Unit Seed produces deterministic hardware tolerances.

## Done when

- [x] A precomputed Koren 6386 plate-current transfer-curve lookup table (with transformer load line baked in and smooth cubic/Hermite interpolation) evaluates differential push-pull output `f(V_bias + v_in) - f(V_bias - v_in)` with zero transcendental calls in the inner sample loop.
  - The load-line gain is folded into the current scale and output makeup (no per-point solve); the nonlinear transformer/output stage is ticket 05.
- [x] Given a 1 kHz sine driven to 2 dB, 6 dB, and 15 dB GR (THD/Color = 100%, Unit Seed = 0), measured THD increases strictly monotonically across all three depths.
- [x] Given Bias swept across 0, 5, and 10 at fixed Input and Threshold (Unit Seed = 0), static input-vs-output curves show lower onset threshold, softer initial knee transition, and steeper high-level compression ratio as Bias increases.
  - **Scope note (agreed 2026-12-05):** in ticket 02 the 6386 stage is an open-loop VCA, so this is verified in the control-voltage domain (onset and slope of gain reduction versus control voltage at Bias 0/5/10). The input-vs-output curve requires the detector and feedback loop, and is verified in ticket 03.
  - Verified: onset control voltage falls monotonically with Bias and the dB-per-volt steepness rises (see Evidence).
- [x] Given Unit Seed = 0 at 8 dB GR, Balance = 0% holds 2nd harmonic at least 20 dB below 3rd harmonic, while Balance = +/- 100% raises 2nd harmonic by at least +10 dB.
- [x] `THD/Color = 0%` evaluates the local linear tangent slope around `V_bias` (preserving exact gain-reduction math with zero added harmonic distortion), `100%` is nominal modeled behavior, and `200%` scales harmonic drive smoothly without clipping glitches.
- [x] `Calibration` (-24 to -10 dBFS, default -18) shifts the digital-to-analog operating reference level cleanly.
- [x] `Unit Seed = 0` yields ideal unperturbed curves; non-zero seeds (e.g., 101 vs 202) apply deterministic component tolerance offsets producing repeatable differences within +/- 0.3 dB GR and +/- 1.5 dB harmonic balance, and identical seeds produce bit-identical renders.
- [x] Unhappy path handled: extreme grid overdrive (+24 dBFS input or extreme Bias/Balance) clamps smoothly inside table bounds without NaN, Inf, or wraparound artifacts.
- [x] Tests cover each item above in `mesh_dsp_tests` and `analyze.py`, and the full check suite passes.

## Evidence (2026-12-05, regenerated after review)

- `mesh_dsp_tests` has 41 cases / 4708 assertions; the ticket-02 cases cover table interpolation versus the analytic curve over the full grid (current error < 5e-4, slope error < 2e-4), THD monotonicity, THD/Color 0 versus full-curve gain, Color 200% drive scaling, Balance, per-channel Bias independence, Bias onset/steepness, seeded determinism at a fixed control voltage across six representative seeds, calibration ratio, silence DC, NaN parameters, near-FLT_MAX input, and +24 dBFS drive through the engine.
- THD at 100% Color, Seed 0, **-6 dBFS drive**: **0.76% at 2 dB GR, 1.15% at 6 dB, 6.13% at 15 dB**. Measured monotonic down to -18 dBFS; below roughly -20 dBFS the model is not monotonic, so monotonicity is claimed only at and above -18 dBFS. The acceptance test uses -6 dBFS.
- Per-channel Bias is independent: Ch1 Bias 5 / Ch2 Bias 0 produces different left and right outputs.
- Balance at 8 dB GR: 2nd harmonic **194 dB below** the 3rd at 0%; **+11.3 dB (+100%) / +12.4 dB (-100%)**. Silence with Balance at +/-100% renders exactly zero (quiescent term subtracted), so there is no static DC offset; the attack thump arrives with the dynamics in ticket 03.
- Bias 0/5/10 (control-voltage scan, 0.1 V steps, GR relative to each bias's own rest gain): onset **6.2 / 3.4 / 1.4 V**, steepness **0.89 / 1.25 / 2.35 dB/V**.
- Unit Seed: at a fixed ideal 8 dB control voltage, seeds 1, 42, 101, 202, 500 and 9999 stay within 0.3 dB GR and 1.5 dB 3rd-harmonic level of the ideal curve; the same seed renders bit-identically. A 600-seed sweep of the same math gives a worst case of 0.92 dB H3 and 0.105 dB GR at the chosen tolerances. The seed perturbs cutoff, exponent, knee, and current scale; the current scale is a real gain tolerance because makeup is normalized against the ideal slope.
- Color 200%: the drive-scaling branch is exercised from 0% to 200% with fundamental continuity within 1 dB and rising harmonics above 100%.
- Non-finite parameters (NaN/Inf Bias, Balance, Color, Calibration, control voltage) are clamped to safe defaults; +Inf grid volts clamp to the table end, and near-FLT_MAX input stays finite at the default Color (the 0 x Inf cancellation is gone).
- +24 dBFS through `MeshEngine` (default Color, Balance 100%) stays finite and bounded.
- Provenance: the tube parameters are a phenomenological Koren soft-knee fit, not fitted to a measured 6386 specimen. That is recorded here rather than implied; a measured fit is a possible follow-up.
- Configuration: `mesh_render --cell varmu --reduction-db <2|6|15>` sets the static operating point; `analyze.py` probes two depths, measures the realized reduction, renders the three depths, and reports THD `ok` only when it rises strictly and the depths match within 0.5 dB.
- Table build (8193 nodes, Hermite) runs in `prepare()`/`setParams()`; `process()` performs table reads and arithmetic per sample with no `pow`/`exp`. `setParams` is message-thread only.
- Scope note: gain reduction is set by the control voltage; the detector and timing network that drive it land in ticket 03, which also verifies the input-vs-output curve and the full Time Constant Target Table.
- Known limitation recorded for follow-up: THD monotonicity versus GR does not hold below about -20 dBFS drive with the current curve; ticket 03/05 should revisit the model if low-level coloration matters.

## Notes

- Files: `dsp/include/mesh_dsp/koren_curve.h`, `dsp/src/koren_curve.cpp`, `dsp/include/mesh_dsp/var_mu_cell.h`, `dsp/src/var_mu_cell.cpp`, `tests/dsp/var_mu_tests.cpp`.
- Test seam: `mesh_dsp_tests` + `mesh_render --cell varmu --reduction-db` + `tools/analysis/analyze.py`.
- Keep all DSP processing stereo-pair friendly (`IGainCell`) so SIMD optimization in Ticket 05 slots in cleanly.
- `IGainCell::setParams` was added (default no-op) so the engine can forward the parameter tree.
