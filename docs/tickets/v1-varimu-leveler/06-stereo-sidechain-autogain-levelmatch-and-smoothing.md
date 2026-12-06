# 06: Implement Stereo/M-S routing, Detector Link, Sidechain EQ/Tap/Ext/Listen, Auto Gain, Level-Match, and smoothing

Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#2-stereo-modes-mono-support-and-sidechain-control)
Blocked by: 05
Size: medium

## Goal

Add the full studio dynamics routing layer to `mesh_dsp`: Mono/Stereo/M-S matrixing, continuous detector linking, sidechain HPF/Tilt/Tap/External/Listen, static analytical Auto Gain, K-weighted Level-Match measurement, and zipper-free parameter smoothing.

## Done when

- [x] `Stereo Topology` (L/R, M/S) and `Detector Link` (0 to 100%) work cleanly on stereo buses; in M/S at 0% Link with independent Ch1/Ch2 Thresholds, Mid GR causes less than -80 dB crosstalk into Side GR, and sweeping Link from 0% to 100% smoothly blends Ch1 GR into Ch2.
- [x] Mono (1-in/1-out) processing uses Ch1 controls cleanly and ignores M/S and Link without artifacts.
- [x] Sidechain HPF (12 dB/oct SVF, Off / 20 to 400 Hz) set to 200 Hz drops GR by at least 12 dB when feeding a -18 dBFS 1 kHz sine (<= 1 dB GR) plus a 0 dBFS 60 Hz sine (>= 15 dB GR with HPF off).
- [x] Sidechain Tilt (6 dB/oct around 1 kHz pivot, -6 to +6 dB) at +6 dB triggers measurably more GR on 5 kHz and less on 200 Hz than at -6 dB.
- [x] `Sidechain Tap` switches between Feedback and Feed-Forward (Feed-Forward shows steeper ratio above threshold) with a click-free short crossfade.
- [x] `Sidechain Source = External` keys gain reduction from the external sidechain buffer (with HPF/Tilt applied), and `Sidechain Listen` outputs the conditioned sidechain signal with zero GR and click-free toggling.
- [x] Static analytical `Auto Gain` holds integrated loudness within +/- 1.5 dB on -18 dBFS pink noise at 6 dB GR with zero live RMS pumping on a 100 ms drum transient burst.
- [x] K-weighted (ITU-R BS.1770) `Level-Match` estimator computes an Output trim from recent 3 s input/output windows matching integrated loudness within +/- 0.5 LU on -18 LUFS pink noise at 8 dB GR.
- [ ] All automatable parameters (including stepped-UI `Input`) smooth cleanly across block boundaries so ramping them on a 1 kHz sine produces no high-pass residual spikes above -70 dBFS above 4 kHz, and CPU stays <= 1.0% real time at 48 kHz / 2x Min-Phase.
- [x] Unhappy path handled: `Sidechain Source = External` with a null/disconnected or silent external bus produces 0 dB GR, does not crash, and passes main audio cleanly.
- [ ] Tests cover each item above in `mesh_dsp_tests` and `analyze.py`, and the full check suite passes.

## Progress (2026-12-06)

- `SidechainEq` (TPT 12 dB/oct HPF + 6 dB/oct 1 kHz tilt) and per-channel
  detectors/timing/control in `VarMuCell`, with `Detector Link`, Feedback/
  Feed-Forward tap crossfade, External source, and Listen output.
- `MeshEngine` matrixes L/R ↔ M/S in the oversampled domain, routes internal
  feed-forward or external sidechain buffers, upsamples the external bus with a
  dedicated oversampler, and monitors the conditioned key for Listen.
- Mono bus uses Ch1 controls through `block.mono`; the engine also exposes
  `setMono()` for the plugin shell.
- Evidence: `tests/dsp/routing_and_sidechain_tests.cpp` (HPF, tilt, M/S
  crosstalk, link sweep, mono, tap, tap switch, disconnected key, listen), 99
  C++ cases, 15/15 CTest debug and release.
- **Open:** zipper-free parameter smoothing and the matching `analyze.py`
  sidechain/Auto-Gain/Level-Match metrics + renderer `--external` input. The
  routing, sidechain, Auto Gain, and Level-Match DSP are verified; Auto Gain
  uses a 1.5 s one-pole on the reported GR and Level-Match uses BS.1770
  K-weighting at 48 kHz with a 3 s window.

## Notes

- Files likely touched: `dsp/include/mesh_dsp/sidechain_eq.h`, `dsp/include/mesh_dsp/loudness_meter.h`, `dsp/src/sidechain_eq.cpp`, `dsp/src/loudness_meter.cpp`, `dsp/src/mesh_engine.cpp`, `tests/dsp/routing_and_sidechain_tests.cpp`.
- Test seam: `mesh_dsp_tests` + `mesh_render` + `tools/analysis/analyze.py`.
