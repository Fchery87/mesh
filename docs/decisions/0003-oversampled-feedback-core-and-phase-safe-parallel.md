# 0003: Oversampled feedback core, transfer-curve 6386 model, and phase-safe parallel path

Status: accepted
Date: 2026-12-05

## Context

Three technical flaws in the initial plan would break audio quality if implemented as written:
1. Polyphase IIR oversampling introduces nonlinear phase shift and non-zero group delay, causing comb filtering when blended with an unprocessed dry signal (Wet/Dry Mix) and dry bleed in Delta mode.
2. Running the feedback detector at the base sample rate while oversampling the gain cell inserts downsampler delay inside a 0.2 ms feedback loop, causing overshoot, ringing, or instability and AM sideband aliasing.
3. A 1D "gain-versus-bias" lookup table behaves like a linear VCA and does not generate rising signal-dependent harmonic distortion as gain reduction increases.

## Decision

1. **6386 push-pull transfer curve:** Model the variable-mu gain cell as a differential push-pull evaluation of a Koren-fitted plate-current transfer curve with the transformer load line baked in: `I_out = f(V_bias + v_in) - f(V_bias - v_in)`. Perturb one side's bias or gain via `Balance` to produce controllable even harmonics and control-voltage thump. When `THD/Color = 0%`, evaluate the local linear tangent around `V_bias` and bypass transformer/output saturation so ballistics remain intact with zero added distortion.
2. **Oversampled feedback core:** Run the stereo-pair gain cell (`IGainCell`), feedback sidechain tap, sidechain amplifier/rectifier, stereo CV link, and 1- and 2-capacitor RC timing network together at the oversampled rate.
3. **Phase-safe parallel Mix and Delta inside the oversampled domain:** Tap `dry_os` immediately after the input upsampler and perform parallel Mix (`mix * wet_os + (1 - mix) * dry_os`) and Delta (`wet_os - dry_os`) inside the oversampled domain before the single shared downsampler. This guarantees identical phase and magnitude response between dry and wet in both Minimum-Phase IIR and Linear-Phase FIR modes with zero extra filter cost. At exact `Mix = 0%` or True Bypass, route dry audio through a pure integer delay matching `getLatencySamples()` so latency-compensated nulls stay below -120 dBFS.
4. **Honest latency and RT-safe switching:** Pre-allocate all oversampling filter banks and buffers up to 8x (both phase modes) in `prepareToPlay`. Crossfade smoothly on live oversampling or phase changes, and update `setLatencySamples` only in `prepareToPlay` or via message-thread `AsyncUpdater` (never on the audio thread).
5. **State-aware silence gating:** Never sleep or bypass the nonlinear DSP on silent input until all stateful elements (timing capacitors, output bias sag, transformer state, filter states) have decayed within epsilon of rest.

## Options considered

1. **Oversampled feedback core + transfer curve + in-domain parallel mix (chosen):** Guarantees zero comb filtering and exact Delta null in both IIR and FIR modes without extra filters, preserves authentic rising THD with GR, and keeps 0.2 ms feedback stable within the 1% CPU budget.
2. **Allpass phase-matched dry path outside the oversampler:** Adds an extra allpass chain and still leaves near-Nyquist magnitude rolloff mismatches that prevent clean broadband Delta nulls.
3. **Full Wave Digital Filter (WDF) circuit simulation per sample:** Highest physical fidelity, but risks exceeding the 1% CPU budget per stereo instance; individual WDF sub-blocks (such as the timing network) remain optional if trapezoidal RC integration falls short.

## Consequences

- Parallel drum-bus and mix-bus compression and Delta monitoring have identical wet/dry phase and magnitude across the full audio band in both Min-Phase and Linear-Phase modes.
- Pre-allocating up to 8x in `prepareToPlay` uses a few extra kilobytes of RAM per instance in exchange for guaranteed lock-free, allocation-free live quality switching.
- Phase 0 will still evaluate 1st- or 2nd-order ADAA on memoryless sub-stages (transformers/output stage) as a potential CPU optimization alongside 2x/4x oversampling, while 4x oversampling remains the baseline for the -90 dBFS aliasing target.
