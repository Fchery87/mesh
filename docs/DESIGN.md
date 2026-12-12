# Mesh v1 UI design: Precision Slate

Status: approved for Ticket 09
Spec: [v1-varimu-leveler.md](specs/v1-varimu-leveler.md#5-studio-ui-metering-presets-and-state-persistence)
Ticket: [09-hidpi-vector-ui-metering-and-presets.md](tickets/v1-varimu-leveler/09-hidpi-vector-ui-metering-and-presets.md)
Interactive prototype: [ui-prototypes.html](../plugin/prototype/ui-prototypes.html) (`?variant=A`)
Glossary: [GLOSSARY.md](GLOSSARY.md)

## 1. Visual direction and constraints

Mesh uses the **Precision Slate** design (Variant A from the UI prototype). It is an architectural telemetry console built for long mixing and mastering sessions in dark control rooms.

Hard constraints:

- **No neon or glow effects.** All accents are matte, desaturated studio tones: brushed brass for active controls and control-voltage telemetry, burnt oxide for threshold and gain reduction.
- **Pure vector rendering.** Every knob, scale tick, meter bar, trace, and icon draws via JUCE 9 vector primitives (`juce::Graphics`, `juce::Path`, `juce::ColourGradient`). No bitmap filmstrips or raster skins.
- **No third-party trademarks.** Never include `Fairchild`, `UnFairchild`, `Teletronix`, `LA-2A`, or `cockos-effects` in labels, tooltips, preset names, or metadata.
- **Glossary fidelity.** Use the exact terms in [GLOSSARY.md](GLOSSARY.md) (`Bias`, `Balance`, `Calibration`, `Control Gang`, `Delta`, `Detector Link`, `Level-Match`, `True Bypass`, `Unit Seed`).
- **Audio-thread isolation.** The UI reads lock-free atomics at 60 Hz. It never locks a mutex shared with `processBlock`, allocates on the audio thread, or calls `MessageManager` from audio callbacks.

## 2. Color tokens (`MeshPalette`)

Define all colors as `inline constexpr juce::uint32` constants inside `plugin/src/ui/MeshPalette.h`. Do not hardcode hex values inside components.

| Token | Hex (ARGB) | Role |
|---|---|---|
| `bgChassis` | `0xff17191c` | Outer plugin frame |
| `bgTopBar` | `0xff131518` | Top utility and preset bar |
| `bgTelemetry` | `0xff121417` | Telemetry spine and plot backgrounds |
| `bgRow1` | `0xff1a1d21` | Channel 1 and Channel 2 decks |
| `bgBridge` | `0xff15171b` | Center Control Gang and Stereo Topology bridge |
| `bgRow2` | `0xff181a1e` | Sidechain, Color, and Parallel / Loudness row |
| `bgDrawer` | `0xff121417` | Collapsible Setup Drawer |
| `bgControl` | `0xff1c1f24` | Inactive buttons, preset selector, inputs |
| `bgControlHover` | `0xff262a31` | Button hover fill |
| `bgSegmentTrack` | `0xff14161a` | Segmented switch well |
| `bgSegmentActive` | `0xff2b3038` | Active neutral segment (`L/R`, `M/S`, `FB`, `FF`, `INT`, `EXT`) |
| `bgKnobBody` | `0xff242830` | Machined outer knob body |
| `bgKnobCapTop` | `0xff2c313b` | Top stop of inner knob cap vertical gradient |
| `bgKnobCapBottom` | `0xff181b20` | Bottom stop of inner knob cap vertical gradient |
| `bgGangedTint` | `0x06c89b54` | Subtle tint over Channel 2 deck while Control Gang is on |
| `borderChassis` | `0xff2c3037` | Outer 1 px chassis border |
| `borderHairline` | `0xff262a31` | Section dividers and panel seams |
| `borderControl` | `0xff2e333c` | Default button and input outline |
| `borderControlHover` | `0xff444b57` | Hovered button outline |
| `borderKnob` | `0xff3c424e` | Outer ring stroke on rotary knobs |
| `tickMark` | `0xff3f4652` | Radial tick marks around rotary encoders |
| `gridLine` | `0xff20242c` | Meter track background and oscilloscope dB grid lines |
| `inkPrimary` | `0xffe4e7ec` | Primary labels, numeric readouts, active values |
| `inkBright` | `0xffeef0f4` | Wordmark, knob pointers, high-emphasis text |
| `inkSecondary` | `0xff8e95a0` | Knob captions, inactive button labels, channel tags |
| `inkMuted` | `0xff7c8390` | Section eyebrows, submark, secondary telemetry labels |
| `inkScale` | `0xff5c6370` | Meter scale ticks (`-20`, `-12`, `-6`, `-3`, `0`) |
| `accentBrass` | `0xffc89b54` | Primary rotary arcs, Gang active border, Auto Gain, 6386 curve, lock badges |
| `accentBrassText` | `0xffe7c68c` | Text inside brass-highlighted pills and readouts |
| `accentBrassFill` | `0x24c89b54` | Active fill for brass toggles and Level-Match sweep |
| `accentOxide` | `0xffb86b4b` | Threshold arcs, GR bars, GR secondary trace, Delta border |
| `accentOxideText` | `0xffe8a78c` | Live GR numeric readouts, peak GR label, Delta text, 6386 operating dot |
| `accentOxideFill` | `0x2eb86b4b` | Active fill for Delta toggle |
| `meterVuLow` | `0xff5d6a78` | Output VU bar left stop |
| `meterVuMid` | `0xff98a8b8` | Output VU bar 74% stop |
| `meterVuHot` | `0xffc89b54` | Output VU bar 100% stop |
| `scCurveNormal` | `0xff8b9ab0` | Sidechain filter curve stroke |
| `scCurveListen` | `0xffe7c68c` | Sidechain filter curve stroke while Sidechain Listen is active |

## 3. Typography and formatting

Use two type roles: a geometric sans for headings and labels, and a tabular monospace for all numeric values, telemetry, and switch labels.

| Role | Preferred face | Windows fallback | Sizes (logical px at 100%) |
|---|---|---|---|
| Wordmark | Space Grotesk Bold | Bahnschrift / Segoe UI Semibold | `14 px`, tracking `+0.22em` |
| Section eyebrows | JetBrains Mono Medium | Cascadia Mono / Consolas | `9.5 px`, uppercase, tracking `+0.10em` to `+0.12em` |
| Channel headers | Space Grotesk Bold | Segoe UI Semibold | `11 px`, uppercase, tracking `+0.14em` |
| Knob labels | Space Grotesk Semibold | Segoe UI Semibold | `10 px`, uppercase, tracking `+0.09em` |
| Numeric readouts and pills | JetBrains Mono Medium | Cascadia Mono / Consolas | `10.5 px`, tabular numerals |
| Scale ticks and secondary units | JetBrains Mono Regular | Cascadia Mono / Consolas | `8.5 px` to `9.5 px` |

Font asset rule: `Space Grotesk` and `JetBrains Mono` are SIL OFL 1.1. Before bundling `.ttf` binaries into `BinaryData`, run `vet-dependency` per `AGENTS.md`. If keeping zero bundled font assets for v1, use `Segoe UI` and `Cascadia Mono` (falling back to `Consolas`), which ship on Windows 10/11 and keep the binary small.

Value formatting rules:

- Gain (`Input`, `Output`, `Sidechain Tilt`): explicit sign, 1 decimal place (`+3.0 dB`, `-1.0 dB`, `+0.0 dB`).
- Unitless dials (`Threshold`, `Bias`): 2 decimal places (`4.90`, `5.60`).
- Percentages (`Detector Link`, `THD/Color`, `Mix`, `Balance`): integer with `%` (`100%`, `105%`, `0% (NULL)`, `+18%`).
- `Sidechain HPF`: `Off` when `< 20 Hz`, otherwise integer Hz (`90 Hz`).
- `Time`: exact choice string (`1`..`6`, `VAR1`..`VAR4`).
- `VAR` Attack / Release: `0.1 ms` to `36.0 ms` (1 decimal), release `< 1000 ms` as integer ms (`240 ms`) and `>= 1000 ms` as 2-decimal seconds (`1.25 s`).
- `Calibration`: 1 decimal place with `dBFS` (`-18.0 dBFS`).
- Latency readout: integer samples and milliseconds at current host sample rate (`0 smp (0.00 ms)`, `4 smp (0.08 ms)`, `64 smp (1.33 ms)`).

## 4. Base geometry and HiDPI scaling

Base logical dimensions (at 100% scale):

- **Closed Drawer:** `1020 x 564` px.
- **Open Drawer:** `1020 x 700` px (`+136 px` appended cleanly at the bottom edge).
- **Scale range:** `75%` (`765 x 423`) to `200%` (`2040 x 1128`), matching Ticket 09's 75% to 200% requirement.

Layout stability rule: reserve the `48 px` ballistic sub-strip inside Row 1 at all times so switching `Time` between fixed positions (`1`..`6`) and variable positions (`VAR1`..`VAR4`) never resizes the host window or jumps the controls below. In modes `1`..`6`, that strip displays the active time constant's attack/release behavior (`Fixed single-RC` or `Dual-cap Program-Dependent`); in `VAR1`..`VAR4`, it swaps in the continuous `Attack` and `Release` sliders.

Scaling implementation in JUCE 9:

1. Lay out all child components in logical coordinates (`1020 x 564` or `1020 x 700`) inside a root `content_` container, and apply `content_.setTransform(juce::AffineTransform::scale(scaleFactor_))` on resize, OR scale every metric through a single helper `px(float logical)`. The transform approach keeps all `Graphics` calls vector-sharp on Windows HiDPI displays because JUCE renders transformed vector paths at native physical DPI.
2. Lock aspect ratio with `juce::ComponentBoundsConstrainer` (`setFixedAspectRatio(logicalW / logicalH)`) and set `setResizeLimits(765, 423, 2040, 1128)` (updated when Drawer opens or closes).
3. Include a corner resizer plus quick scale presets (`75%`, `100%`, `125%`, `150%`, `200%`) in a right-click context menu on the top bar.

## 5. Layout blueprint

```text
+--------------------------------------------------------------------------------------+ 46 px
| [M] MESH | VAR-MU LEVELER   [<  Mix Bus Glue  v  >]   [A|B|->] [↶][↷] [Δ] [BYP] [⚙]  | Top Bar
+---------------------+-------------------------------------------+--------------------+ 142 px
| VU / GR TELEMETRY   | GAIN REDUCTION HISTORY · 60 HZ   PEAK -dB | 6386 TRANSFER  FB  |
| L OUT       -5.6 dB | 0  -------------------------------------- |    /------         | Telemetry
| [======VU====]      | -3  \_/\___/\_/\____/\_                   |   /  *             | Spine
|             [==GR=] | -6                                        |  /                 |
| R OUT       -5.6 dB | -12                                       | /                  |
| [======VU====]      | -18                                       |                    |
|             [==GR=] |                                           |                    |
| -20  -12 -6 -3 0 dB |                                           |                    |
+---------------------+--------------+----------------------------+--------------------+ 236 px
| * CH 1 · L        TC 2 · 0.2/800ms |   [ GANG ON ]   | * CH 2 · R   TC 2 · 0.2/800ms |
|                                    |                 |                               |
| (IN) (THR) (BIAS) (TIME) (OUT)     |   [ L/R | M/S ] | (IN) (THR) (BIAS) (TIME) (OUT)| Row 1:
|                                    |                 |                               | Dual-Ch
| [Fixed: 0.2 ms / 0.8 s single-RC]  |    (DET LINK)   | [Fixed: 0.2 ms / 0.8 s ...]   | Core +
| (or VAR Attack / Release sliders)  |      100%       | (or VAR Attack / Release)     | Bridge
+------------------------------------+-----+-----------+-------------------------------+ 140 px
| SIDECHAIN CONDITIONING          INTERNAL | STAGE COLOR | PARALLEL & LOUDNESS  DRY-OS |
| [Plot] (HPF) (TILT)  [FB|FF]             |             |        [ AUTO GAIN     ON ] | Row 2:
|                      [INT|EXT]           | (THD/COLOR) | (MIX)                       | Utility
|                      [SC LISTEN]         |    105%     |        [   LEVEL-MATCH    ] | Strip
+------------------------------------------+-------------+-----------------------------+
| (Collapsible Setup Drawer — 136 px when open, 0 px when closed)                      |
| CALIBRATION [LOCK] | PUSH-PULL BALANCE | UNIT SEED [LOCK] | OVERSAMPLING & PHASE     |
| [=====-18.0 dB===] | [====0% (NULL)===]| [0] [RND][IDEAL] | [Off|2x|4x|8x] [MIN|LIN] | Drawer
|                    |                   |                  | RENDER: [Same|2x|4x|8x]  |
+--------------------------------------------------------------------------------------+
```

### Section geometry and details

1. **Top Utility Bar (`46 px`, padding `0 16 px`)**
   - Left: `22 x 22` rounded-square M vector glyph (`#C89B54` stroke), `MESH` wordmark, vertical `1 px` divider, `VAR-MU LEVELER` submark.
   - Center: preset group (`‹` prev button, preset combo box `min-width 150 px`, `›` next button).
   - Right: segmented `A | B | →` compare control (`→` calls `copyAtoB()`), `Undo` / `Redo` icon buttons (dimmed to `0.42` opacity when stack is empty), `Δ DELTA` toggle (oxide active state), `BYPASS` toggle (high-contrast neutral active state), `SETUP` toggle (brass active state, opens Drawer).

2. **Telemetry Spine (`142 px`, columns `230 px | flex | 205 px`)**
   - **VU / GR panel (`230 px`):** Displays `0 VU = -18` calibration tag, Ch1 (`L` or `M`) and Ch2 (`R` or `S`) paired bar meters. Top bar (`7 px` height) fills left-to-right for Output VU (`-42` to `0 dBFS`) using `meterVuLow -> meterVuMid -> meterVuHot`. Bottom bar (`7 px` height) fills right-to-left in `accentOxide` for Gain Reduction (`0` to `20 dB`). Numeric GR value aligns right in `accentOxideText`.
   - **Rolling GR History (`flex`):** 180-sample circular buffer updated at 60 Hz (`3.0 s` visible window). Horizontal gridlines at `0`, `-3`, `-6`, `-12`, `-18 dB`. Ch1 draws as a `1.6 px` `accentBrass` stroke with `0x28c89b54` fill down from `0 dB`. When `Control Gang` is off or `Detector Link < 95%`, Ch2 overlays as a dashed `1.25 px` `accentOxide` stroke. Top-right shows decaying peak hold (`PEAK -x.x dB`); clicking the plot resets peak hold.
   - **6386 Transfer Curve (`205 px`):** Plots static input-vs-output dB (`-36` to `0 dB`) with a dashed `1:1` diagonal reference line, a `2.0 px` `accentBrass` curve computed analytically from active `ch1_threshold`, `ch1_bias`, and `tap` (`FB` vs `FF`), and a live `3.2 px` `accentOxideText` operating dot tracking current smoothed input/output level.

3. **Row 1: Dual-Channel Core and Center Bridge (`236 px`, columns `1fr | 144 px | 1fr`)**
   - **Channel Banks (Ch1 left, Ch2 right):**
     - Header: `6 px` brass dot + channel label (`CH 1 · L` / `CH 2 · R` in L/R; `CH 1 · MID` / `CH 2 · SIDE` in M/S), right-aligned time constant readout (`TC 2 · 0.2ms / 800ms` or `VAR2 · 6.2ms / 610ms`).
     - Five rotary encoders in an even 5-column grid: `Input` (`48 px`, bipolar, 9 ticks, 1 dB UI detents), `Threshold` (`52 px`, `accentOxide`, 11 ticks), `Bias` (`48 px`, 11 ticks), `Time` (`48 px`, 10-position stepped, 10 ticks), `Output` (`48 px`, bipolar, 9 ticks).
     - Ballistics sub-strip (`44 px` box at bottom of bank): displays `Attack` and `Release` horizontal sliders when `Time >= VAR1`, or the fixed/program-dependent summary when `Time` is `1`..`6`.
     - When `Control Gang` is ON, Channel 2 bank renders `bgGangedTint` over `bgRow1` so the operator immediately sees that both banks track together.
   - **Center Bridge (`144 px`):**
     - `GANG ON` / `SPLIT` full-width toggle with interlocking link SVG icon.
     - `L/R | M/S` segmented switch.
     - `DET LINK` (`42 px`) rotary knob (`0–100%`).
   - **Mono (`1-in/1-out`) bus handling:** When the host configures a mono bus layout, Ch2 bank, `L/R | M/S`, `GANG`, and `DET LINK` render disabled at `0.38` opacity with non-interactive hit testing, and Ch1 header reads `CH 1 · MONO`.

4. **Row 2: Modern Mixing Strip (`140 px`, columns `1.55fr | 0.70fr | 1.25fr`)**
   - **Sidechain Conditioning:** `102 x 62` log-frequency response plot (`20 Hz` to `20 kHz`, plotting 12 dB/oct SVF HPF + 6 dB/oct 1 kHz tilt), `SC HPF` (`40 px`) and `SC TILT` (`40 px`, bipolar) knobs, plus right-aligned `FB | FF`, `INT | EXT`, and `SC LISTEN` switches.
   - **Stage Color:** centered `THD / COLOR` (`48 px`, `0–200%`) knob with `6386` label.
   - **Parallel & Loudness:** `MIX` (`46 px`, `0–100%`) beside stacked `AUTO GAIN` (`ON/OFF`) and `LEVEL-MATCH` button. While `MeshAudioProcessor::isLevelMatchMeasuring()` is true, `LEVEL-MATCH` animates a left-to-right `accentBrassFill` progress bar across the button and changes label to `MEASURING LUFS...`; on completion, it briefly flashes the applied trim (`MATCHED +1.4 dB`) for 2.5 seconds.

5. **Collapsible Setup Drawer (`136 px`, columns `1.15fr | 1.15fr | 1.0fr | 1.6fr`)**
   - **Calibration:** horizontal slider (`-24.0` to `-10.0 dBFS`, `0.1 dB` step) + readout + `LOCKED / UNLOCK` button (`calibration_lock`, default locked).
   - **Push-Pull Balance:** horizontal bipolar slider (`-100%` to `+100%`, double-click or center snap to `0% (NULL)`).
   - **Unit Seed:** numeric entry box (`0`..`9999`), `RND` randomizer button (1..9999), `IDEAL` zero button (`0`), and `LOCKED / UNLOCK` button (`unit_seed_lock`, default locked).
   - **Oversampling & Phase:** `Live OS` (`Off | 2x | 4x | 8x`), `Phase` (`MIN | LIN`), `Render OS` (`Same | 2x | 4x | 8x`), and live latency readout queried from `expectedLatencySamples()`.

## 6. Parameter-to-control map

Every parameter in `plugin/src/ParameterLayout.h` maps to one explicit control:

| Parameter ID (`mesh_ids`) | Location | Control | Range / Choices | Default |
|---|---|---|---|---|
| `ch1_input`, `ch2_input` | Row 1 Ch1/Ch2 | Bipolar knob (1 dB UI detents) | `-20.0` to `+20.0 dB` | `0.0 dB` |
| `ch1_threshold`, `ch2_threshold` | Row 1 Ch1/Ch2 | Hero oxide knob | `0.00` to `10.00` | `0.00` |
| `ch1_bias`, `ch2_bias` | Row 1 Ch1/Ch2 | Brass knob | `0.00` to `10.00` | `5.00` |
| `ch1_time`, `ch2_time` | Row 1 Ch1/Ch2 | 10-step detent knob | `1..6`, `VAR1..VAR4` | `1` |
| `ch1_attack`, `ch2_attack` | Row 1 VAR strip | Horizontal slider (visible on VAR) | `0.0` to `1.0` (mapped ms) | `0.5` |
| `ch1_release`, `ch2_release` | Row 1 VAR strip | Horizontal slider (visible on VAR) | `0.0` to `1.0` (mapped ms/s) | `0.5` |
| `ch1_output`, `ch2_output` | Row 1 Ch1/Ch2 | Bipolar knob | `-18.0` to `+18.0 dB` | `0.0 dB` |
| `control_gang` | Row 1 Bridge | Toggle button | `Off` / `On` | `On` |
| `topology` | Row 1 Bridge | Segmented switch | `L/R` / `M/S` | `L/R` |
| `link` | Row 1 Bridge | Brass knob | `0%` to `100%` | `100%` |
| `hpf` | Row 2 Sidechain | Brass knob (`< 20` snaps Off) | `Off`, `20` to `400 Hz` | `Off` |
| `tilt` | Row 2 Sidechain | Bipolar knob | `-6.0` to `+6.0 dB` | `0.0 dB` |
| `tap` | Row 2 Sidechain | Segmented switch | `Feedback` / `Feed-Forward` | `Feedback` |
| `source` | Row 2 Sidechain | Segmented switch | `Internal` / `External` | `Internal` |
| `listen` | Row 2 Sidechain | Toggle button | `Off` / `On` | `Off` |
| `thd` | Row 2 Color | Brass knob | `0%` to `200%` | `100%` |
| `mix` | Row 2 Parallel | Brass knob | `0%` to `100%` | `100%` |
| `auto_gain` | Row 2 Parallel | Toggle button | `Off` / `On` | `Off` |
| `delta` | Top Bar | Oxide toggle button | `Off` / `On` | `Off` |
| `bypass` | Top Bar | High-contrast toggle (`kIsBypass`) | `Off` / `On` | `Off` |
| `calibration` | Drawer | Horizontal slider | `-24.0` to `-10.0 dBFS` | `-18.0 dBFS` |
| `calibration_lock` | Drawer | Lock pill | `Off` / `On` | `On` |
| `balance` | Drawer | Bipolar slider (0% center detent) | `-100%` to `+100%` | `0%` |
| `unit_seed` | Drawer | Numeric field + `RND` / `IDEAL` | `0` to `9999` | `0` |
| `unit_seed_lock` | Drawer | Lock pill | `Off` / `On` | `On` |
| `live_os` | Drawer | Segmented switch | `Off`, `2x`, `4x`, `8x` | `2x` |
| `render_os` | Drawer | Segmented switch | `Same`, `2x`, `4x`, `8x` | `4x` |
| `phase` | Drawer | Segmented switch | `Min-Phase` / `Linear-Phase` | `Min-Phase` |

Non-parameter UI actions wired directly to `MeshAudioProcessor`: `Preset` selector (`loadPresetState`), `A/B` (`toggleAB`), `→` (`copyAtoB`), `Undo` / `Redo` (`undoManager()`), and `Level-Match` (`triggerLevelMatch()` / `cancelLevelMatch()`).

## 7. Interaction and ergonomics

- **Rotary knob physics:** Vertical drag uses `155 px` for full travel, switching to `520 px` while `Shift` is held. Mouse wheel nudges one detent (or ~3% of range; fine step with `Shift`). `Alt`+click or right-click resets to the parameter's default value.
- **Stepped `Input` detents:** Dragging `Input` snaps to `1 dB` increments unless `Shift` is held. Host automation continues to interpolate smoothly without quantization.
- **Direct keyboard numeric entry:** Double-clicking any rotary knob or its readout opens an inline `juce::TextEditor` directly over the readout cell. `Enter` or focus loss strips unit suffixes (`dB`, `Hz`, `%`), parses the number, clamps to the parameter's legal range (snapping HPF values in `(0, 20)` to `20 Hz`), and commits via `beginChangeGesture` / `setValueNotifyingHost` / `endChangeGesture`. `Escape` or non-numeric input reverts to the prior value with no error dialog.
- **Control Gang behavior:** While `control_gang` is true, user edits to any Ch1 or Ch2 control call `MeshAudioProcessor::setGangedParameterValue(paramId, value)` so the companion channel follows in lockstep while both parameters remain independently automatable in the DAW.
- **True Bypass feedback:** When `bypass` is active, dim the Telemetry Spine, Row 1, and Row 2 to `0.56` alpha so bypassed state is obvious without hiding control values.
- **Motion discipline:** Keep transitions fast (`140–200 ms`, ease-out) for Drawer toggle and hover states. Never animate parameter knobs lagging behind user drag or host automation.

## 8. Lock-free 60 Hz metering and JUCE architecture

### Audio-to-UI meter bridge

Extend `MeshAudioProcessor` with a small lock-free snapshot of `std::atomic<float>` values written once per `processBlock` (zero allocations, zero locks):

- `inPeakDb_[2]`, `outVuDb_[2]` (ballistic VU smoothed inside `processBlock` or via block RMS + UI exponential smoothing)
- `grDb_[2]` (per-channel instantaneous block max GR in dB; `gainReductionDb_` continues to publish `max(Ch1, Ch2)` for `PreSonus::IGainReductionInfo`)
- `inLufsDb_`, `outLufsDb_` (already present on `MeshAudioProcessor`)

The editor runs a `juce::Timer` at `60 Hz` (`startTimerHz(60)`). Each tick reads the atomics once, updates the UI-owned `180`-sample circular GR history buffer (`std::array<float, 180>` per channel), updates peak hold decay, and calls `repaint()` on the `TelemetryPanel` component only. Static controls repaint only when a parameter value changes.

### Proposed source tree (`plugin/src/`)

| File | Responsibility |
|---|---|
| `plugin/src/PluginEditor.h` / `.cpp` | Root `AudioProcessorEditor`, scaling/constrainer, top bar, 60 Hz timer, Control Gang routing, safe teardown |
| `plugin/src/ui/MeshPalette.h` | All ARGB color tokens and layout constants |
| `plugin/src/ui/MeshValueFormat.h` | Value formatting, VAR ballistics bridge (`mesh_dsp::ballisticsFor`), and numeric-entry parser |
| `plugin/src/ui/MeshLookAndFeel.h` / `.cpp` | Vector rotary knob renderer, segmented switches, flat studio sliders, combo box, inline numeric editor styling |
| `plugin/src/ui/RotaryKnob.h` / `.cpp` | Composite knob + label + double-click numeric entry readout + detent/Shift/Alt-reset handling |
| `plugin/src/ui/SegmentedControl.h` / `.cpp` | Multi-option studio segmented switch bound via `ParameterAttachment` |
| `plugin/src/ui/TogglePill.h` / `.cpp` | Boolean pill toggle (`Gang`, `Delta`, `Bypass`, `Listen`, `Auto Gain`, `Lock`) |
| `plugin/src/ui/TelemetryPanel.h` / `.cpp` | Output VU / GR bars (`L/R`, `M/S`, `MONO`), 60 Hz rolling GR history canvas, live 6386 transfer curve plot |
| `plugin/src/ui/SidechainPlot.h` / `.cpp` | Live 12 dB/oct SVF HPF + 6 dB/oct 1 kHz tilt log-frequency plot |
| `plugin/src/ui/SetupDrawer.h` / `.cpp` | Collapsible Drawer housing Calibration + Lock, Balance, Unit Seed + Lock, Oversampling, Phase Mode, latency readout |
| `plugin/src/FactoryPresets.h` / `.cpp` | Curated factory preset definitions serialized as `juce::ValueTree` and loaded via `loadPresetState()` |

### Editor lifecycle safety

- Store all `APVTS` attachments after the components they attach to (so C++ destroys attachments before components).
- Call `stopTimer()` first inside `~MeshAudioProcessorEditor()`.
- Never capture raw `this` in async callbacks without `juce::Component::SafePointer<MeshAudioProcessorEditor>`.
- Rapid editor open/close/resize while audio is running must leave zero leaks (`JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR`) and zero audio glitches.

## 9. Curated factory presets

All factory presets load through `MeshAudioProcessor::loadPresetState()` so locked `Calibration` and `Unit Seed` values are preserved.

| Preset | Ch1 / Ch2 In | Thresh | Bias | Time (VAR Atk/Rel) | Out | Gang / Topo / Link | THD | SC HPF / Tilt / Tap | Mix / AutoGain | Balance |
|---|---|---|---|---|---|---|---|---|---|---|
| `Init` | `0 / 0` | `0.0 / 0.0` | `5.0 / 5.0` | `1` | `0.0 / 0.0` | `On / L-R / 100%` | `100%` | `Off / 0.0 / FB` | `100% / Off` | `0%` |
| `Mix Bus Glue` | `+3 / +3` | `4.9 / 4.9` | `5.6 / 5.6` | `2` | `+1.8 / +1.8` | `On / L-R / 100%` | `105%` | `90 Hz / -1.0 / FB` | `100% / On` | `0%` |
| `Drum Bus Punch` | `+5 / +5` | `5.8 / 5.8` | `4.2 / 4.2` | `VAR2 (0.68 / 0.24)` | `+2.8 / +2.8` | `On / L-R / 85%` | `135%` | `120 Hz / +1.5 / FF` | `72% / Off` | `+18%` |
| `Vocal Smooth` | `+3 / +3` | `4.8 / 4.8` | `6.4 / 6.4` | `5` | `+2.5 / +2.5` | `On / L-R / 100%` | `115%` | `140 Hz / +2.2 / FB` | `100% / On` | `0%` |
| `Parallel Smash` | `+9 / +9` | `8.2 / 8.2` | `7.4 / 7.4` | `1` | `+5.2 / +5.2` | `On / L-R / 100%` | `175%` | `80 Hz / 0.0 / FF` | `34% / Off` | `-32%` |
| `M/S Width` | `+2 / +3` | `4.6 / 2.8` | `5.2 / 4.0` | `3 / 6` | `+1.5 / +2.4` | `Off / M-S / 22%` | `110%` | `110 Hz / -1.5 / FB` | `100% / Off` | `+8%` |

## 10. Verification checklist for Ticket 09

- `mesh_plugin_tests` covers factory preset loading with Calibration/Seed locks, Control Gang companion updates, numeric-entry parser clamping/revert edge cases, and automated forbidden-trademark scanning across preset names and UI strings.
- `pluginval validate --strictness-level 10` passes with editor creation, resizing, rapid open/close during audio, and state recall enabled.
- Standalone `Mesh.exe` launches cleanly on Windows x64, renders sharply at `75%`, `100%`, `125%`, `150%`, and `200%` scale with zero overlapping or clipped controls, and runs the 60 Hz rolling GR trace smoothly.
- Live DAW smoke test verifies ergonomics, keyboard numeric entry, Level-Match trim, Drawer persistence, and multi-instance stability.

## 11. Brand identity and Windows icon package

Mesh ships a cohesive Precision Slate desktop, taskbar, titlebar, and brand asset package under `plugin/assets/`, generated reproducibly by `tools/assets/generate_brand_assets.py`.

### Optical icon split

- **Desktop / Explorer / Start master (`48–1024 px`):** `plugin/assets/svg/mesh-icon-master.svg` -> `plugin/assets/icons/mesh-icon-big.png` (`1024 x 1024`). Features the chamfered anodized slate tile, recessed rotary dial with 11 calibration ticks and a brushed brass sweep arc, architectural brass `M` monogram, and burnt-oxide operating-point dot.
- **Taskbar / Titlebar optical master (`16–32 px`):** `plugin/assets/svg/mesh-icon-small.svg` -> `plugin/assets/icons/mesh-icon-small.png` (`64 x 64`). Omits fine dial ticks, widens stroke weight, and lightens the outer bevel rim (`#616A7A` -> `#353B45`) so the icon reads clearly on both Windows 11 dark and light taskbars.

### Package inventory

| Path | Purpose |
|---|---|
| `plugin/assets/svg/mesh-icon-master.svg` | 1024 x 1024 master desktop emblem vector |
| `plugin/assets/svg/mesh-icon-small.svg` | 64 x 64 optically simplified taskbar/titlebar vector |
| `plugin/assets/svg/mesh-icon-mono-{light,dark}.svg` | Monochrome vector marks for DAW tags, trays, and print |
| `plugin/assets/svg/mesh-wordmark-{dark,light}.svg` | Horizontal lockups (`M` emblem + `MESH` + `VAR-MU LEVELER`) |
| `plugin/assets/svg/mesh-banner.svg` | 1280 x 640 release/documentation banner |
| `plugin/assets/icons/mesh.ico` | Multi-resolution Windows icon (`16, 24, 32, 48, 64, 128` 32-bit DIB + `256` PNG) |
| `plugin/assets/icons/mesh-icon-{16..1024}.png` | Complete PNG export ladder (`mesh-icon-big.png` and `mesh-icon-small.png` wired to JUCE) |
| `plugin/assets/icons/mesh-wordmark-{dark,light}.png` | Rasterized 2x horizontal lockups (`1520 x 360`) |
| `plugin/assets/icons/mesh-banner.png` | Rasterized release banner (`1280 x 640`) |
| `plugin/assets/brand-kit.html` | Self-contained visual QA sheet testing dark/light Windows 11 taskbars, titlebars, and desktop tiles |

### JUCE 9 Windows embedding

`plugin/CMakeLists.txt` passes `ICON_BIG` (`mesh-icon-big.png`) and `ICON_SMALL` (`mesh-icon-small.png`) to `juce_add_plugin(Mesh ...)`. JUCE's `juceaide winicon` compiles the Windows resource icon into `Mesh.exe` so Explorer, Desktop shortcuts, Taskbar, Alt-Tab, and the Standalone window titlebar pick up the native Mesh icon automatically.

