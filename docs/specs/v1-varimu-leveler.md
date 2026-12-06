# Spec: Mesh v1 Variable-Mu Tube Leveler

Status: agreed
Related: [ADR 0001](../decisions/0001-juce-9-windows-vst3-over-clap-first.md), [ADR 0002](../decisions/0002-cpp20-dsp-first-over-jsfx-prototype.md), [ADR 0003](../decisions/0003-oversampled-feedback-core-and-phase-safe-parallel.md), [GLOSSARY](../GLOSSARY.md)

## Problem

Existing variable-mu tube compressor plugins either consume heavy CPU per instance, lack modern mixing tools (built-in sidechain EQ, phase-safe parallel blend, Delta listen, loudness matching), or cost $149 to $199 for closed commercial suites. The studio needs a fast, musical variable-mu tube leveler built as a clean, DAW-agnostic Windows x64 VST3 that can sit on mono tracks, stereo buses, drum buses, and mix buses without CPU strain or parallel phase smear.

## Goal

Ship Mesh v1 as a verified, low-CPU Windows x64 VST3 (plus Standalone test app) delivering authentic 670-style variable-mu compression, rising tube and transformer character, phase-safe parallel workflow, and clean studio controls across any VST3 host.

## User stories and acceptance criteria

### 1. Variable-mu compression, ballistics, and tube character
As a mix engineer, I want Mesh to compress with authentic 670-style soft-knee ballistics and depth-dependent tube harmonics so that 3 dB of gain reduction glues gently while 15 dB turns dense and colorful.

- Given Calibration = -18 dBFS, Bias = 5, Unit Seed = 0, and a 1 kHz step tone rising from -60 dBFS to a level producing 10 dB steady GR at 48 kHz (2x oversampling), when measuring 10 to 90% GR attack time and 63.2% GR recovery release time across Time Constants 1 through 6 and the min/max endpoints of VAR1 through VAR4, then every measurement matches the Time Constant Target Table below within +/- 10%.
- Given Time Constant position 5 or 6 with the same setup, when comparing 63.2% release recovery after a 50 ms burst versus a 2 s sustained burst at 12 dB GR, then the 2 s burst recovers at least 2.0x slower, verifying Program-Dependent Release.
- Given a 1 kHz sine driven to 2 dB, 6 dB, and 15 dB GR with THD/Color = 100% and Unit Seed = 0, when measuring harmonic spectra, then total harmonic distortion increases strictly monotonically across all three depths (THD at 2 dB < THD at 6 dB < THD at 15 dB).
- Given Bias swept across 0, 5, and 10 at fixed Input and Threshold (Unit Seed = 0), when plotting static input-vs-output dB curves, then increasing Bias lowers onset threshold and softens initial knee transition while steepening high-level compression ratio monotonically.
- Given Input = 0 dB, Threshold = 0 (0 dB GR), THD/Color = 100%, and Unit Seed = 0, when sweeping a -18 dBFS sine from 20 Hz to 20 kHz at 48 kHz (and 20 Hz to 18 kHz at 44.1 kHz), then magnitude response stays within +0 / -0.5 dB.
- Given Unit Seed = 0 and a 1 kHz sine at 8 dB GR, when comparing Balance = 0% versus Balance = +/- 100%, then Balance = 0% holds 2nd harmonic at least 20 dB below 3rd harmonic, while Balance = +/- 100% raises 2nd harmonic by at least +10 dB and introduces measurable DC/sub-50 Hz attack thump on fast step transients.
- Given audio drops to digital silence (-inf dBFS) while at 15 dB GR on Time Constant 6, when waiting 5 seconds and feeding a new signal, then timing capacitors, output bias sag, transformer state, and filter states have continued decaying smoothly without premature DSP sleep, and no click exceeds -90 dBFS on resumption.

### 2. Stereo modes, mono support, and sidechain control
As a mix engineer, I want L/R, M/S, continuous detector linking, mono track support, and built-in sidechain shaping so I can control stereo width and low-end pumping without routing external plugins.

- Given Stereo Topology = M/S, Detector Link = 0%, and independent Ch1 (Mid) / Ch2 (Side) Thresholds, when feeding a correlated mono kick (Mid) and panned cymbal (Side), then Mid gain reduction produces less than -80 dB crosstalk into Side gain reduction.
- Given Detector Link swept across 0%, 50%, and 100% in L/R or M/S mode with signal on Ch1 only, when measuring Ch2 gain reduction, then Ch2 GR scales smoothly from 0% to 100% of Ch1 GR.
- Given a Mono (1-in/1-out) bus layout, when processing audio, then Mesh uses Ch1 parameters cleanly, ignores M/S and Link without artifacts, and passes `pluginval` mono bus checks.
- Given Sidechain HPF (12 dB/oct SVF) set to 200 Hz, with Threshold set so a -18 dBFS 1 kHz sine yields <= 1 dB GR while a 0 dBFS 60 Hz sine yields >= 15 dB GR (HPF off), when enabling HPF at 200 Hz on the combined signal, then gain reduction drops by at least 12 dB.
- Given Sidechain Tilt (6 dB/oct around a 1 kHz pivot) set to +6 dB versus -6 dB, when feeding equal-level 200 Hz and 5 kHz tones separately, then +6 dB triggers measurably more GR on 5 kHz and less on 200 Hz (and the reverse at -6 dB).
- Given Sidechain Tap switched from Feedback to Feed-Forward at identical Input, Threshold, and Bias, when plotting the static transfer curve above threshold, then Feed-Forward produces a steeper effective compression ratio and tighter peak control, and switching taps mid-audio produces no clicks (crossfaded).
- Given Sidechain Source = External with an active 1 kHz key signal on the sidechain bus (and HPF/Tilt applied), when main audio is below threshold, then the external key drives gain reduction cleanly; when Sidechain Listen is enabled, output monitors the conditioned key signal with zero GR.
- Given Sidechain Source = External when the external bus is disconnected or silent, when main audio plays, then Mesh produces 0 dB GR, does not crash, and passes main audio cleanly.

### 3. Phase-safe parallel Mix, Auto Gain, Level-Match, True Bypass, and Delta
As a mix engineer, I want parallel compression, honest loudness-matched A/B, and Delta monitoring without comb filtering or loudness tricks.

- Given Mix = 0% or True Bypass (`kIsBypass`) enabled across every oversampling and phase mode, when comparing output against input shifted by `getLatencySamples()`, then output nulls below -120 dBFS.
- Given Mix = 50%, 0 dB GR, and THD/Color = 0% at 2x, 4x, or 8x in either Min-Phase or Linear-Phase mode, when feeding a broadband sweep (20 Hz to 20 kHz at 48 kHz), then magnitude ripple stays within +/- 0.1 dB (in-domain dry/wet blend, zero comb filtering).
- Given Delta enabled with 0 dB GR and THD/Color = 0% in any oversampling or phase mode, when feeding broadband pink noise, then output nulls below -110 dBFS; with 8 dB GR active, Delta outputs only removed dynamics and added coloration.
- Given Auto Gain enabled on -18 dBFS pink noise at 6 dB GR, when comparing integrated loudness against bypassed audio, then output stays within +/- 1.5 dB using static analytical makeup only (zero live RMS gain pumping on a 100 ms drum transient burst).
- Given steady -18 LUFS pink noise at 8 dB GR, when triggering the one-shot Level-Match button after 3 seconds of audio, then Output adjusts so toggling True Bypass matches integrated K-weighted loudness (ITU-R BS.1770) within +/- 0.5 LU.
- Given each combination of Oversampling (Off, 2x, 4x, 8x) and Phase Mode (Min-Phase, Linear-Phase), when querying `getLatencySamples()`, then OS=Off reports exactly 0 samples, Linear-Phase reports exact FIR half-order integer tap delay (<= 2 ms at 48 kHz for 2x and 4x), and Min-Phase reports rounded 1 kHz passband group delay matching measured delay within +/- 1 sample.

### 4. Oversampling, aliasing, determinism, and CPU budget
As a studio producer running large sessions, I want low CPU load, clean highs at heavy compression, and bit-identical offline bounces.

- Given stereo 48 kHz audio at 2x Min-Phase oversampling, 100% Mix, and 6 dB steady GR, when running a 10-second release-build benchmark (median of 10 runs after warmup) on a modern x64 core, then processing time stays at or below 1.0% of real time.
- Given Oversampling = Off (1x) at 44.1 kHz and 48 kHz with Time Constant 1 (0.2 ms attack) and 15 dB GR, when processing step transients and sweeps, then the feedback loop remains strictly stable with no runaway oscillation and exact 0-sample latency.
- Given a 10 kHz sine at -6 dBFS driven to 15 dB GR at 4x oversampling (48 kHz base rate), when inspecting the FFT spectrum across 20 Hz to 20 kHz, then all aliased components stay below -90 dBFS.
- Given `setNonRealtime(true)` with Render Oversampling higher than Live Oversampling (for example 4x render vs 2x live), when prepared for offline render, then Mesh runs at Render Oversampling using pre-allocated buffers (zero audio-thread allocations) and updates latency safely off the audio thread.
- Given two separate offline renders with identical audio, state, and Unit Seed, when diffing output WAVs sample by sample, then the renders are bit-identical (null at -inf dBFS).
- Given Unit Seed = 101 versus Unit Seed = 202 (versus ideal Seed = 0), when measuring static GR and harmonic balance, then non-zero seeds introduce small repeatable differences (within +/- 0.3 dB GR and +/- 1.5 dB harmonic balance).

### 5. Studio UI, metering, presets, and state persistence
As a mix engineer, I want an uncluttered, resizable studio interface with accurate meters and safe preset loading.

- Given the plugin window is opened in any VST3 host or Standalone app, when resized between 75% and 200% scale on standard and HiDPI Windows displays, then all vector controls, labels, and meters render sharply with zero clipping or overlap, and double-clicking any knob supports direct keyboard numeric entry.
- Given the front panel is displayed, when inspecting top-level controls, then only primary mixing controls (Ch1/Ch2 Input, Threshold, Bias, Time/VAR + Attack/Release when VAR is active, Output, Control Gang, Stereo Topology + Link, THD/Color, Sidechain HPF/Tilt/Tap/Source/Listen, Mix, Auto Gain, Level-Match, True Bypass, Delta, plus Preset bar, A/B, and Undo/Redo) appear up front; Calibration (with Preset Lock toggle), Balance, Unit Seed, Live/Render Oversampling, and Phase Mode live in a collapsible Drawer.
- Given compression is active, when inspecting meters, then the UI shows smooth VU/GR metering with a rolling GR history trace, and the VST3 wrapper reports live `max(Ch1, Ch2)` gain reduction via `PreSonus::IGainReductionInfo`.
- Given Calibration is set to -14 dBFS (locked) and Unit Seed = 42, when loading a preset, then Calibration and Unit Seed stay preserved unless unlocked; A/B compare switches cleanly without clicks; Undo/Redo restores prior edits.
- Given valid saved state, when `setStateInformation` runs, then every parameter, Calibration lock, and Unit Seed restores identically; given truncated, corrupt, or unknown-version state bytes, `setStateInformation` falls back safely to defaults without crashing or outputting non-finite samples.
- Given the built plugin metadata, parameter names, and factory presets, when scanned by automated tests, then none contain forbidden third-party trademarks (`cockos-effects`, `Fairchild`, `UnFairchild`, `Teletronix`, `LA-2A`).

### 6. DAW-agnostic VST3 robustness and audio-thread safety
As a user working across multiple DAWs, I want Mesh to be rock-solid under odd buffer sizes, high sample rates, rapid automation, and hostile inputs.

- Given `Mesh.vst3` is tested with `pluginval` v2 (`validate --strictness-level 10`), when the suite completes, then every check passes with zero errors, and instance construction completes in < 50 ms.
- Given audio buffers of size 1, 7, 32, 64, 128, 512, 1024, and 4096 samples across sample rates 44.1, 48, 88.2, 96, and 192 kHz, when processing audio, then timing constants remain rate-invariant (within +/- 10%) and output contains no buffer-boundary artifacts.
- Given NaN, +Inf, -Inf, +1000.0, or subnormal (`1e-30`) samples injected into main or sidechain inputs, when processing audio, then outputs stay finite, denormals do not spike CPU, and the engine recovers cleanly on normal audio.
- Given continuous block-boundary ramps of every automatable parameter while processing a 1 kHz sine, when measuring high-pass residual energy above 4 kHz against a smooth reference, then smoothed parameters produce no zipper noise spikes above -70 dBFS; switching discrete modes (Oversampling, Phase Mode, Sidechain Tap/Source/Listen, Delta) applies a short click-free crossfade.

## Test seams

All automated verification goes through five seams:

1. **C++ DSP unit and benchmark suite (`mesh_dsp_tests` via CTest):** Tests `mesh_dsp` directly for Koren transfer-curve math, Balance symmetry, state-decay silence gating, OS=Off stability, NaN/Inf/denormal fuzzing, Unit Seed determinism, rate invariance, and release-build CPU budget.
2. **Headless render CLI (`mesh_render`) + Python analysis (`uv run tools/analysis/analyze.py`):** Renders synthetic test signals through `mesh_dsp` and validates static GR curves, all 10 time-constant step responses, frequency response, rising THD vs GR, aliasing floor, parallel phase ripple, and Delta null. Supports optional drop-in WAV files for manual comparison plots.
3. **Headless JUCE processor tests (`mesh_plugin_tests` via CTest):** Links the JUCE `AudioProcessor` without GUI to test Mono/Stereo/External-Sidechain bus layouts, `getLatencySamples()`, `setNonRealtime()`, `PreSonus::IGainReductionInfo`, preset Calibration/Seed locks, A/B and Undo/Redo, corrupt `setStateInformation` fallback, `< 50 ms` instantiation time, and forbidden-trademark string checks.
4. **VST3 compliance and regression (`pluginval` v2):** Runs `pluginval validate --strictness-level 10` plus `pluginval test` golden-WAV acceptance checks on `Mesh.vst3`.
5. **Live DAW smoke test (manual human check):** Loads `Mesh.vst3` (and `Mesh.exe` Standalone) on Windows x64 in the user's DAWs to verify UI ergonomics, musical voicing on real mixes, automation feel, and multi-instance session stability.

## Decisions that constrain the build

### Time constant target table

| Mode | Attack (10 to 90% GR) | Release (63.2% GR recovery) | Behavior |
|---|---|---|---|
| 1 | 0.2 ms | 0.3 s | Fixed single-RC |
| 2 | 0.2 ms | 0.8 s | Fixed single-RC |
| 3 | 0.4 ms | 2.0 s | Fixed single-RC |
| 4 | 0.8 ms | 5.0 s | Fixed single-RC |
| 5 | 0.4 ms | 2.0 s (short) / up to 10.0 s (sustained) | Dual-capacitor Program-Dependent |
| 6 | 0.2 ms | 0.3 s (short) / up to 25.0 s (sustained) | Dual-capacitor Program-Dependent |
| VAR1 | 0.1 to 4.5 ms | 30 ms to 1.2 s | Continuous Attack/Release knobs |
| VAR2 | 0.2 to 9.0 ms | 50 ms to 2.4 s | Continuous Attack/Release knobs |
| VAR3 | 0.4 to 18.0 ms | 110 ms to 4.8 s | Continuous Attack/Release knobs |
| VAR4 | 0.8 to 36.0 ms | 200 ms to 9.6 s | Continuous Attack/Release knobs |

### Static VST3 parameter schema and automation classes

- **Per-channel automatable (Ch1 = L/M, Ch2 = R/S; smoothed):**
  - `Input` (-20 to +20 dB; stepped 1 dB detents in UI, smoothly interpolated on automation), `Threshold` (0 to 10), `Bias` (0 to 10), `Attack` (normalized 0 to 1 mapped to active VAR range), `Release` (normalized 0 to 1 mapped to active VAR range), `Output` (-18 to +18 dB).
- **Per-channel discrete (Ch1, Ch2; crossfaded/stepped):**
  - `Time` (1 to 6, VAR1 to VAR4).
- **Global automatable (smoothed):**
  - `Detector Link` (0 to 100%), `THD/Color` (0 to 200%), `Sidechain HPF` (Off, 20 to 400 Hz), `Sidechain Tilt` (-6 to +6 dB), `Mix` (0 to 100%), `Balance` (-100% to +100%).
- **Global discrete (crossfaded where audio-affecting):**
  - `Stereo Topology` (L/R, M/S), `Sidechain Tap` (Feedback, Feed-Forward), `Sidechain Source` (Internal, External), `Sidechain Listen` (Off, On), `Auto Gain` (Off, On), `True Bypass` (`kIsBypass`), `Delta` (Off, On).
- **Non-automatable configuration / UI state (saved in state blob):**
  - `Control Gang` (On/Off, default On), `Calibration` (-24 to -10 dBFS, default -18), `Calibration Lock` (default On), `Unit Seed` (0 to 9999, default 0 or seeded on fresh insert, preset-locked by default), `Live Oversampling` (Off, 2x, 4x, 8x; default 2x), `Render Oversampling` (Same, 2x, 4x, 8x; default 4x), `Phase Mode` (Min-Phase, Linear-Phase; default Min-Phase), `Level-Match` (UI trigger action writing Output), `A/B` slot, `Undo/Redo`.

### Architectural boundaries

- **Standalone DSP boundary:** `dsp/` (`mesh_dsp`) compiles as pure C++20 with zero JUCE headers.
- **v2 Opto seam (`IGainCell`):** `IGainCell` operates on an oversampled stereo pair, taking 2-channel audio, 2-channel conditioned sidechain, and detector Link amount, and returning 2-channel audio plus per-channel GR. `VarMuCell` is the sole v1 implementation.
- **Supported bus layouts:** Mono (1-in/1-out) and Stereo (2-in/2-out), each with optional Mono/Stereo External Sidechain input bus.
- **Audio-thread rules:** Zero heap allocations, locks, or I/O in `processBlock` / `mesh_dsp::process`; FTZ/DAZ enabled at callback entry; max 8x oversampling buffers pre-allocated in `prepareToPlay`; `setLatencySamples` called only off the audio thread.
- **VST3 metadata:** Manufacturer `Mesh`, product `Mesh`, 4-character plugin code `Msh1`.
- **Target platform:** Windows x64 VST3 and Standalone via JUCE 9 + CMake 3.31 + Ninja + MSVC 14.44 (VS 2022 Build Tools). Build artifacts stay inside `build/`; any copy to `C:\Program Files\Common Files\VST3` is an explicit manual user action.

## Out of scope

- Optical (T4 / LA-2A) gain cell implementation (v2; only the `IGainCell` interface seam is in v1).
- JSFX prototype or REAPER-specific extensions/APIs.
- macOS (VST3/AU), Linux, and CLAP builds or CI runners (code stays portable, not built or tested in v1).
- Commercial licensing/DRM, installers, code signing, notarization, and marketing materials.
- Automated hosting or capture of third-party VST3 trial plugins.

## Open questions

- **ADAA on memoryless sub-stages** (resolved by Phase 0 measurements): Whether adding 1st- or 2nd-order ADAA to the transformer/output stages lets 2x oversampling approach the -90 dBFS aliasing floor cheaper than 4x alone.
