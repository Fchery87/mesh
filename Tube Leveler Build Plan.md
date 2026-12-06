## Contents

1. [Recommendation](#verdict)
2. [LA-2A vs Fairchild](#opto-vs-mu)
3. [UnFairchild hardware](#hardware)
4. [UnFairchild plugin](#plugin)
5. [Where it falls short](#gaps)
6. [Market in Oct 2026](#market)
7. [2026 baseline features](#baseline)
8. [Our compressor spec](#spec)
9. [DSP design](#dsp)
10. [Build route](#route)
11. [Roadmap](#roadmap)
12. [Testing](#testing)
13. [Risks and naming](#risks)
14. [Sources](#sources)

cockos-effects · research & build plan · 4 October 2026

# A tube leveler for REAPER that beats the UnFairchild

The UnFairchild is a variable-mu tube compressor, not an LA-2A-style optical one. We recommend building a variable-mu core modelled on the 670 family, with an optional optical mode for the LA-2A behaviour you asked for, and winning on CPU cost, CLAP support and a modern workflow, which are the plugin's weak spots.

**Character**Variable-mu cell (670 style) as the main engine, plus an Opto cell (LA-2A style) on a switch.

**Build route**Voice the DSP in a JSFX prototype inside REAPER, then ship a C++ plugin (JUCE 8 with CLAP extensions) as CLAP, VST3 and AU.

**Where we win**Light CPU load, zero-latency default, CLAP, Linux, sidechain EQ, M/S, auto gain, resizable UI, presets and A/B.

## LA-2A style vs Fairchild style

Both are vintage tube compressors with few controls and a smooth, "set it and leave it" reputation, which is why they get lumped together. Inside they work very differently, and that difference is what you hear.

|  | Fairchild 670 / UnFairchild (variable-mu) | Teletronix LA-2A (optical) |
| --- | --- | --- |
| **Gain element** | Remote-cutoff triodes (6386) in push-pull. More control voltage lowers the tubes' gain (their "mu"). | T4 cell: an electroluminescent panel shining on a cadmium-sulphide photoresistor. More light means less resistance and more attenuation. |
| **Attack** | 0.2–0.8 ms (fast) | about 10 ms (slow, soft) |
| **Release** | Switchable time constants, 0.3 s to 25 s; positions 5 and 6 are program dependent. | Two-stage: roughly 60 ms for the first half, then 1–15 s for the rest, longer after heavy compression ("memory"). |
| **Ratio and knee** | No ratio knob. Very soft knee, and the effective ratio climbs as you push harder. | About 3:1 in Compress, much higher in Limit. Soft knee. |
| **Controls** | Input, Threshold, Time Constant, DC Threshold (bias), stereo mode (Left/Right or Lateral/Vertical, i.e. M/S). | Peak Reduction, Gain, Compress/Limit, plus a rear HF emphasis trim on the sidechain. |
| **Sound** | Fast enough to catch peaks, thickens and glues, gentle at 2–4 dB, dense and aggressive at 15–20 dB. | Slow and smooth leveling, lets transients through, flattering on vocals and bass. |
| **Typical use** | Mix bus, drum bus, overheads, mastering, vocals. | Vocals, bass, single instruments. |

**What we recommend.** Since the reference you pointed at is the UnFairchild, the main engine should be variable-mu. An LA-2A-only plugin would not sound or behave like it. We add a second gain cell, Opto, switchable from the same panel, so you also get LA-2A-style leveling. Both cells share the transformers, tube output stage, sidechain tools and UI, so the extra cost is mostly in the detector and gain-cell model.

## The UnFairchild hardware

Undertone Audio (UTA), run by producer Eric Valentine, makes the UnFairchild 670M II, a stereo recreation of the Fairchild 670 with modern extras. Tape Op lists it at **$9,995**. It uses eight 6386 tubes in push-pull for the gain-reduction stage, 12AX7-family tubes in the sidechain, and Cinemag recreations of the original transformers.

### Front panel

- **Input Gain** stepped 0–20 (20 dB of padding in 1 dB steps), with per-channel gain trims of about 4 dB.
- **Threshold** per channel.
- **DC Threshold**: shifts the bias range the Threshold acts on, which changes ratio and knee. This is the single most "tone-shaping" control on the unit.
- **Time Constant**: six fixed positions plus four variable ranges (below).
- **Channel mode**: IND (dual mono), LINK, M-S, M-S LINK.
- **Meter mode**: BYP (true bypass), VU, GR, BAL (tube balance).
- **Sidechain insert** switches and send/receive jacks for filtering or external keying.
- Trims for tube balance (push-pull DC balance), GR zero and output gain.

### Time constants

| Position | Attack | Release | Note |
| --- | --- | --- | --- |
| 1 | 0.2 ms | 0.3 s | Original 670 |
| 2 | 0.2 ms | 0.8 s | Original 670 |
| 3 | 0.4 ms | 2 s | Original 670 |
| 4 | 0.8 ms | 5 s | Original 670 |
| 5 | 0.4 ms | 2–10 s | Program dependent |
| 6 | 0.2 ms | 0.3–25 s | Program dependent |
| VAR1 | 0.1–4.5 ms | 30 ms–1.2 s | UTA addition |
| VAR2 | 0.2–9 ms | 50 ms–2.4 s | UTA addition |
| VAR3 | 0.4–18 ms | 110 ms–4.8 s | UTA addition |
| VAR4 | 0.8–36 ms | 200 ms–9.6 s | UTA addition |

From the UnFairchild 670M manual. Positions 5 and 6 use a multi-capacitor timing network, so release depends on how long and how hard the unit has been compressing.

### How it differs from a vintage 670

- Lower plate voltage on the 6386s for longer tube life.
- Simplified sidechain circuit that the manual says keeps the important sonic traits.
- Variable attack/release ranges, DC Threshold with a wider range, M/S modes, sidechain access, true bypass and extra metering.
- Specs: 20 Hz–20 kHz (+0/−0.5 dB), noise −83 dB, THD under 1% at +18 dB, +28 dBm clip.

Tape Op describes the sound as smooth, low distortion, with "magic coloration that tames the high end without any reduction in clarity". Valentine's own pitch is that it changes personality with depth: the character at 4–5 dB of gain reduction is "profoundly different" from 15–20 dB.

## The UnFairchild plugin

| **Full name** | UTA-D UnFairchild 670M mkII |
| --- | --- |
| **Developer** | Undertone Audio with MIXLAND (also known for a 3348 tape plugin). About six months of measuring and listening against the hardware. |
| **Released** | 16–18 September 2024. Latest version listed on KVR is 1.0.8. |
| **Price history** | $249 list / $199 intro at launch → cut to $99 on 30 Sep 2024 (with refunds to earlier buyers) → $149 list now. 14-day trial. |
| **Formats** | VST3, AU, AAX (Mac, Apple Silicon native); VST3, AAX (Windows). **No CLAP. No Linux.** |
| **Controls** | Everything on the hardware: per-channel Input, Threshold, DC Threshold, Time Constant (6 + VAR with attack/release), IND/LINK/M-S modes, internal or external sidechain. Plus three digital extras: **Output**, **Wet/Dry Mix** and an overall **THD** amount. |
| **Oversampling** | Present (a user mentions being limited to 2x), but rates and filter type are not documented publicly. |
| **Latency** | Not documented. |
| **Presets** | Yes, factory presets such as "Snare Smack" and "Soul Drum". |
| **UI** | Skeuomorphic copy of the hardware panel. Rekkerd found it "intimidating" at first. Resizing is not documented. |

### What reviewers and users say

- **Sound is the selling point.** Rekkerd: competes well with the UAD and Waves Fairchilds, "punchier, smoother, fuller" depending on settings. KVR's single user review (5/5): "Closest to an UnFairchild ITB." An Engineears user called it the most analog-sounding software they had tried, even with no compression applied.
- **CPU cost is the main complaint.** The same Engineears user could run only one instance per project on a non-Apple-Silicon machine and could not go above 2x oversampling. After an update that claimed improvements, a Cakewalk forum user still reported high CPU and long load times.
- **Pricing confusion.** The quick cut from $249 to $99 drew comments that sales were slow, and that IK Multimedia, PreSonus and others offer Fairchild-style models for less or for free.

The long Gearspace launch thread was blocked from our research tools, so user feedback here comes from KVR, Rekkerd, Engineears and Cakewalk. The volume of independent reviews is small.

## Where the UnFairchild falls short

These are the openings our plugin should target.

| Gap | Evidence | What we do instead |
| --- | --- | --- |
| Heavy CPU | User reports of one instance per project and a 2x oversampling ceiling. | Budget of about 1% of one core per stereo instance at 48 kHz, 2x. Table-driven tube curves, SIMD stereo, oversample only nonlinear stages. |
| No CLAP, no Linux | Vendor format list. | CLAP + VST3 on Windows, macOS and Linux, AU on macOS. REAPER runs on all three. |
| No built-in sidechain EQ | The plugin offers internal/external sidechain routing only; filtering means routing to another plugin, as on the hardware. | Built-in sidechain HPF, tilt and listen button. |
| Undocumented latency and oversampling | Nothing in the product page or press. | Zero-latency default, oversampling shown on the panel, separate render quality, latency reported to the host. |
| Hardware-faithful but busy UI | Rekkerd: "intimidating" at first. | Two-row layout: the six controls that matter up front, the trims and calibration in a drawer. Resizable vector UI. |
| No auto gain or level matching | Only Output and Mix are listed. | Auto gain and a level-matched bypass, so louder never fools you into thinking it is better. |
| Single character | Variable-mu only. | Mu and Opto cells on one panel. |

## The market in October 2026

| Plugin | Type | Strengths | Weak spots |
| --- | --- | --- | --- |
| **UTA-D UnFairchild 670M mkII** $149 | Vari-mu model of one unit | Most praised for raw analog character; M/S, VAR timing, THD and Mix. | CPU, no CLAP or Linux, busy UI, few reviews. |
| **FabFilter Pro-C 3** $199 | Modern multi-style compressor (Jan 2026) | 14 styles including new *Vari-Mu* and *Op-El* (opto), up to 32x oversampling, adjustable lookahead, 6-band sidechain EQ with per-band M/S, auto threshold, CLAP. | Styles evoke the behaviour; it is not a component-level tube model with transformer and tube color. |
| **UAD Fairchild Tube Limiter Collection** | Circuit model of vintage 660/670 | Long-standing reference model, several units. | UAD ecosystem and licensing; no CLAP. |
| **Waves PuigChild 660/670** | Model of a specific studio's units | Cheap on sale, light on CPU. | Older modelling, fewer modern features. |
| **IK T-RackS Fairchild-style models** | Vari-mu model | Inexpensive, part of a suite. | Suite workflow, no CLAP. |
| **UAD Teletronix LA-2A Collection, Waves CLA-2A** | Optical LA-2A models | The opto references most people compare against. | Single-cell, few modern extras. |
| **ReaComp (REAPER stock)** | Clean VCA-style | Free, fast, flexible routing. | No tube character. |

Prices are list prices we verified for the UnFairchild and Pro-C 3. Others change constantly with sales, so check before positioning against them.

**Positioning.** Pro-C 3 now covers "vari-mu and opto behaviour with modern features" well. The UnFairchild covers "deep analog character" but costs a lot of CPU. The open space is deep, component-level tube character that is cheap enough to put on every track, with the modern workflow Pro-C 3 users now expect, and REAPER-native touches no one else bothers with.

## What counts as standard in 2026

### Must have for v1

- CLAP and VST3 (Windows, macOS, Linux), AU on macOS. VST3's SDK has been MIT licensed since October 2025, so there is no licence barrier.
- Apple Silicon native, x64 and ARM64 Windows builds.
- Selectable oversampling (Off, 2x, 4x, 8x) with a separate setting for offline render.
- Correct latency reporting; a zero-latency mode.
- Internal and external sidechain, sidechain HPF, sidechain listen.
- Stereo link amount, dual mono, M/S.
- Mix, Output, auto gain, level-matched bypass.
- Gain-reduction metering with history.
- Presets with categories, A/B compare, undo/redo.
- Resizable, HiDPI vector UI with keyboard input on values.
- Smooth automation (no zipper noise), sample-accurate where the format allows.

### Nice to have

- Delta (hear only what is removed).
- Per-instance "unit" tolerance seeds, so two instances sound slightly different the way two hardware channels do, while renders stay repeatable.
- Calibration (what dBFS equals 0 VU), because tube models react to level.
- Linear-phase oversampling option for mastering.
- Preset browser that loads without resetting calibration.
- REAPER extras: an accompanying JSFX version, sensible parameter names for REAPER's parameter modulation and envelopes.

## Our compressor: product spec

Working name below is a placeholder. The plugin has one signal path with a switchable gain cell.

Shared blocks keep both characters consistent and keep the extra UI and testing work small.

### Controls

| Control | Range | Mu cell | Opto cell |
| --- | --- | --- | --- |
| Cell | MU / OPTO | Switches the gain element and detector; the other controls relabel where needed. |  |
| Input | −20 to +20 dB, 1 dB steps | Drives the tubes and sets compression depth, like the 670's stepped input. | Drives the sidechain and tubes. |
| Threshold / Peak Reduction | 0–10 | Threshold. | Peak Reduction (sidechain gain into the T4). |
| Bias / DC Threshold | 0–10 | Moves the operating point on the 6386 curve: knee and ratio. | Compress ↔ Limit (continuous, with the two classic detents). |
| Time | 1–6, VAR | The six 670 positions; VAR unlocks Attack and Release knobs. | Speed: Classic T4, Faster cell, Slower cell, plus Memory amount. |
| Sidechain | HPF 20–400 Hz, tilt ±6 dB, Ext, Listen | Shared. Feedback or feed-forward tap. |  |
| Stereo | Dual, Link 0–100%, M/S, M/S Link | Shared. |  |
| THD / Color | 0–200% | Scales tube and transformer nonlinearity; 100% is the modelled unit. |  |
| Mix, Output, Auto Gain | 0–100%, ±18 dB, on/off | Shared. |  |
| Drawer | Calibration (0 VU = −24 to −10 dBFS, default −18), Balance (push-pull mismatch/thump), Unit seed, Oversampling (live / render), Phase mode | Advanced, out of the way. |  |

### Performance targets

| Measure | Target |
| --- | --- |
| CPU, stereo, 48 kHz, 2x oversampling | ≤ 1% of one core on an Apple M1 or Ryzen 5000-class CPU |
| Instances | ≥ 100 in a REAPER session at 2x on the same machines |
| Latency, default mode | 0 samples reported (min-phase IIR oversampling) |
| Latency, linear-phase mode | reported exactly, under 2 ms at 48 kHz |
| Load time per instance | \< 50 ms |
| Aliasing at 4x, 10 kHz sine, 15 dB GR | components below −90 dBFS |

## DSP design

Each block is modelled at the level where it affects the sound, and kept cheap everywhere else. Nonlinear stages run oversampled; linear filters and the detector run at the base rate where that is safe.

### 1. Transformers (input and output)

- Linear part: band-limiting high-pass and a gentle HF resonance, fitted to the 20 Hz–20 kHz (−0.5 dB) spec.
- Nonlinear part: level- and frequency-dependent core saturation. Cheap version: pre-emphasis filter, a memoryless soft clipper, matching de-emphasis, so low frequencies saturate first like a real core. Upgrade path if listening tests demand it: a simplified hysteresis model (Jiles–Atherton style) on the output transformer only.

### 2. Mu gain cell

- Model each 6386 as a remote-cutoff triode whose gain falls smoothly as grid bias goes negative. Fit the gain-versus-bias curve to a smooth function and store it as a 1D table with interpolation, instead of solving tube equations per sample.
- Push-pull: the signal hits two halves with opposite polarity; the outputs subtract. With perfect balance, even harmonics and control-voltage "thump" cancel. The **Balance** control adds a small mismatch, which brings back some even harmonics and a little thump on fast attacks, as on a badly trimmed unit.
- THD rises naturally with gain reduction because the tubes move further into the curved region. This is the source of the "different personality at 15–20 dB" behaviour, so it must come from the model, not from a separate saturator.
- Bias / DC Threshold shifts where on the curve the tubes sit at rest, which changes knee and ratio together, as on the hardware.

### 3. Mu sidechain and timing

- Default is feedback detection (sidechain taken after the gain cell), which gives the 670's self-limiting soft ratio. Feed-forward is a switch for tighter control.
- Sidechain amplifier with its own mild saturation, then a full-wave rectifier with a diode-like knee.
- Timing network solved as a small RC circuit with one or two capacitors per position (trapezoidal integration). Positions 5 and 6 use the two-capacitor network so the release really does depend on program history.
- The feedback loop is solved without a unit delay where possible (one Newton step per sample); at 2x and above a one-sample delay is acceptable if it saves CPU and passes listening tests.

### 4. Opto cell (T4)

- Electroluminescent panel: light output follows the sidechain drive with a \~10 ms rise and some nonlinearity.
- CdS photoresistor: resistance responds to light through two state variables, a fast one (roughly 40–80 ms release) and a slow one (seconds). A "history" accumulator lengthens the slow release after long, heavy compression; this is the T4 memory effect.
- Gain is a resistive divider with the cell, followed by the shared tube output stage.
- Compress vs Limit changes the sidechain ratio; the HF emphasis trim becomes the sidechain tilt.

### 5. Tube output stage

Asymmetric soft clipper with a slow bias shift (so heavy bursts produce a little extra 2nd harmonic and sag), scaled by the THD control.

### 6. Oversampling and efficiency

- Polyphase IIR half-band filters for the default zero-latency mode; FIR half-bands for linear phase. Only the gain cell, transformers and output stage are oversampled.
- Process left and right (or mid and side) together in one SIMD register; use tables for every transcendental function.
- Flush denormals; skip the nonlinear path when input is silent; smooth every parameter.
- Unit seed: on instance creation, perturb tube curves, balance and capacitor values by small, seeded amounts. Saved with the project, so renders stay identical.

## Build route

|  | JSFX in REAPER | C++ with JUCE 8 | C++ with iPlug2 |
| --- | --- | --- | --- |
| **Formats** | REAPER only (other hosts need the ysfx wrapper) | VST3, AU, AAX, standalone; CLAP via the clap-juce-extensions add-on (JUCE has no native CLAP yet) | VST3, AU, AAX, CLAP natively, web (WAM) |
| **Speed of iteration** | best edit and hear instantly, no compiler | slower compile, reload host | slower compile, reload host |
| **Performance** | ok scalar EEL2, no SIMD; fine at 1–2x, tight at 8x | best full C++, SIMD | best full C++, SIMD |
| **UI** | basic gfx drawing API | rich vector UI, WebView UI option | good IGraphics vector UI (Skia/NanoVG) |
| **Licence** | Free; source is readable by anyone who has the file | Free tier for small businesses or AGPLv3; paid above that (check juce.com for current thresholds) | Permissive (zlib-style) |
| **Community and docs** | REAPER forum, small | largest | smaller |
| **Best for** | Prototyping and a free REAPER-only version | Commercial cross-DAW product | Commercial product if you want a permissive licence and native CLAP |

**Recommendation: prototype in JSFX, ship in C++ with JUCE 8 plus clap-juce-extensions.**

JSFX lets us voice the tube and opto models inside REAPER with instant edits, which is where most of the sound gets decided. Once the sound is locked, the DSP is ported to a small framework-independent C++ library (with unit tests), wrapped in JUCE for VST3/AU and in clap-juce-extensions for CLAP. Keeping the DSP independent means switching to iPlug2 later is cheap if the JUCE licence becomes a problem. If this stays a personal REAPER tool, the JSFX alone is a complete product.

## Roadmap

Sizes assume one developer working part time and are rough.

Phase 0 · about 1 week

### Measurement rig and references

Python analysis scripts that render test signals through any plugin and plot: static GR curve, attack and release step responses, THD and harmonic spectrum versus GR, IMD, frequency response at several GR depths. Capture the UnFairchild trial, Pro-C 3's Vari-Mu and Op-El styles, and an LA-2A model as listening and measurement references. **Done when** one command produces a comparison report for any plugin.

Phase 1 · 3–4 weeks

### JSFX prototype

Mu cell, timing network, transformers, output stage, then Opto cell. Basic gfx panel with GR meter. Sidechain via REAPER channels 3/4. **Done when** the step responses match the time-constant table within 10%, THD rises with GR as the hardware does, and blind listening on drum bus, vocal and mix bus is preferred or tied against the references.

Phase 2 · 3–4 weeks

### C++ DSP core

Port to a standalone C++20 library with SIMD stereo processing, oversampling, unit tests that compare against the JSFX output (null within −80 dB at 1x) and benchmarks. **Done when** it meets the CPU targets above.

Phase 3 · 3–4 weeks

### Plugin shell and UI

JUCE 8 project with CMake, parameters and state, presets with A/B, auto gain, level-matched bypass, delta, resizable UI with the two-row layout, CLAP build via clap-juce-extensions. **Done when** it passes pluginval (strictest level), clap-validator and auval, and loads in REAPER on all three OSes.

Phase 4 · 2–3 weeks

### Beta

Testers on REAPER, Bitwig, Studio One, Ableton Live, Logic and Cubase. Automation stress tests, project save/load across versions, session-wide CPU tests with 100+ instances. Factory presets written by engineers, not generated.

Phase 5 · 1–2 weeks

### Release

Code signing and notarization, installers, licence system if sold, manual, demo videos, comparison clips. Optional free JSFX "lite" version for REAPER users as a funnel.

## How we prove it is better

- **Behaviour:** automated comparison of GR curves and timing against the hardware table and the reference plugins on every build (CI).
- **Sound:** blind ABX sessions, level matched, on at least drum bus, vocal, bass and full mix.
- **CPU:** per-block benchmarks in CI, plus a REAPER session test with the performance meter; publish the numbers next to the UnFairchild's.
- **Robustness:** pluginval, clap-validator, auval; NaN/denormal fuzzing; extreme automation; sample rates 44.1–192 kHz; buffer sizes 1–4096.
- **Null tests:** bypass and 0% mix must null; render must be bit-identical across runs with the same unit seed.

## Risks and naming

- **Trademarks.** Fairchild, Teletronix, LA-2A and UnFairchild are other people's names. Pick an original product name, describe it as "inspired by classic variable-mu and optical tube levelers", and do not copy their panel artwork.
- **No hardware on hand.** We model from schematics, published specs and plugin references. Renting a 670-style unit and an LA-2A for a measurement day would sharpen phase 1 a lot.
- **Modelling depth vs CPU.** The UnFairchild's CPU problem is the warning. Every model upgrade must pay for itself in a blind test.
- **Pro-C 3 competes on features.** Our case rests on character per CPU cycle plus REAPER-native touches, so measure and publish both.
- **JUCE CLAP gap.** clap-juce-extensions is mature and widely used, but it is a third-party layer; the framework-independent DSP core keeps iPlug2 as a fallback.

## Sources

1. [UnFairchild 670M manual (Undertone Audio, via Thomann)](https://images.static-thomann.de/pics/atg/atgdata/document/manual/unfairchild_670m_manual.pdf)
2. [Tape Op review: UnFairchild 670M II](https://tapeop.com/reviews/gear/125/unfairchild-670m-ii-compressor)
3. [Undertone Audio plugin store page](https://digital.undertoneaudio.com/products/uta-d-unfairchild-670m-mkii-v1-0)
4. [Mix: Undertone Audio and Mixland team up](https://www.mixonline.com/technology/news-products/undertone-audio-mixland-team-for-unfairchild-670m-plug-in)
5. [Sound On Sound: release news](https://www.soundonsound.com/news/undertone-audio-release-unfairchild-670m-plug)
6. [Sonicstate: UnFairchild 670MII in software](https://sonicstate.com/news/2024/10/07/-unfairchild-670mii-in-software/)
7. [Rekkerd review](https://rekkerd.org/review-unfairchild-670m-mkii-compressor-plugin-by-undertone-audio/)
8. [KVR product page and user review](https://www.kvraudio.com/product/unfairchild-670m-mkii-by-undertone-audio)
9. [Engineears user post on CPU use](https://members.engineears.com/post-your-studio-ok24md2r/post/unfair-child-by-uta-the-most-analogue-sounding-software-so-far-lRGetnsCD1t6kol)
10. [Cakewalk forum: price drop to $99](https://discuss.cakewalk.com/topic/81972-price-drop-unfairchild-plug-in-now-99/)
11. [Production Expert: FabFilter Pro-C 3 released](https://www.production-expert.com/production-expert-1/fabfilter-pro-c-3-released-and-pro-q-410-free-update-unveiled)
12. [Sonicstate: VST 3 now under MIT licence](https://sonicstate.com/news/2025/10/30/vst-3-now-available-under-mit-license)
13. [JUCE forum: CLAP support request](https://forum.juce.com/t/fr-support-clap-for-plugins-host-client/51860) and [clap-juce-extensions](https://github.com/free-audio/clap-juce-extensions)
14. [KVR: REAPER adds CLAP support (v6.71)](https://www.kvraudio.com/news/56611)

Prepared 4 October 2026 for the cockos-effects project. LA-2A behaviour figures (attack, two-stage release) are widely published characteristics of the T4 cell rather than measurements we made.