# Glossary

Project-specific terms for Mesh. Specs, tickets, code, and UI labels should use these exact words.

- **ADAA (Antiderivative Antialiasing):** Continuous-time antiderivative evaluation of a memoryless nonlinearity (such as transformer or output-stage clipping) that suppresses aliasing at lower oversampling factors. Does not replace oversampling for time-varying feedback gain modulation.
- **Balance:** Push-pull DC and gain mismatch trim between the two halves of the variable-mu tube stage. At center (0%), even harmonics and control-voltage thump cancel; moving away from center reintroduces 2nd harmonic and subtle attack thump.
- **Bias (DC Threshold):** Operating point on the 6386 transfer curve at rest. Increasing Bias shifts the tubes further toward cutoff, changing knee softness and effective compression ratio simultaneously.
- **Calibration:** Reference level mapping 0 VU to dBFS (range -24 to -10 dBFS, default -18 dBFS), controlling how hard incoming digital audio drives the modeled analog stages. Locked across preset loads by default.
- **Control Gang:** UI toggle (enabled by default) that moves Channel 1 (L/M) and Channel 2 (R/S) controls together while preserving independent per-channel parameters in the VST3 parameter tree.
- **Delta:** Monitoring mode that subtracts phase- and magnitude-matched dry audio from wet audio (`wet_os - dry_os`) inside the oversampled domain so the user hears only removed dynamics and added coloration.
- **Dry-OS (`dry_os`):** The upsampled input tapped immediately after the input upsampler and before the gain cell. Mix and Delta are computed against `dry_os` in the oversampled domain so both paths share one downsampler and cannot comb-filter.
- **Feedback Core:** The tightly coupled oversampled loop containing the stereo-pair gain cell, sidechain tap (feedback or feed-forward), sidechain saturation/rectifier, detector Link blend, and RC timing network.
- **Gain Cell (`IGainCell`):** The swappable oversampled stereo-pair gain-reduction interface inside `mesh_dsp`. v1 implements `VarMuCell`; v2 may add an Opto (T4) cell behind the same interface.
- **Level-Match:** One-shot loudness matching trigger that compares recent input versus wet output K-weighted loudness and writes the compensating trim to Output so toggling True Bypass compares tone and dynamics without volume bias.
- **Linear-Phase FIR Oversampling:** Symmetric Kaiser-windowed polyphase interpolation/decimation with an exact integer half-order delay (64 base samples at 2x-8x in v1). Reports that integer as its latency.
- **Minimum-Phase IIR Oversampling:** Causal elliptic-biquad interpolation/decimation with no pre-ringing and much lower group delay than the FIR path (4-5 base samples in v1). Reports the rounded 1 kHz passband group delay as its latency.
- **Program-Dependent Release:** Multi-capacitor RC release behavior (Time Constant positions 5 and 6) where release duration lengthens automatically after sustained or heavy gain reduction.
- **Transfer Curve:** The nonlinear plate-current response `f(V_g_total)` of a 6386 remote-cutoff triode (with transformer load line baked in), evaluated differentially as `f(V_bias + v_in) - f(V_bias - v_in)`.
- **True Bypass:** Standard VST3 host bypass (`kIsBypass`) that routes dry audio through a pure integer delay matching reported latency so latency-compensated output nulls below -120 dBFS.
- **Unit Seed:** An integer per-instance seed (0 = ideal/unperturbed reference, 1 to 9999 = deterministic component tolerance perturbations) saved with plugin state so offline renders are bit-identical.

## Terms to avoid

- **`cockos-effects`:** Legacy working name from the initial research memo. Never use in code, namespaces, CMake targets, or metadata.
- **Fairchild, UnFairchild, Teletronix, LA-2A:** Third-party trademarks. Acceptable in internal design notes for historical context, never in plugin UI strings, presets, or VST3 product metadata.
- **"Zero-latency IIR":** Do not call an IIR oversampling filter "zero-latency" when its group delay is non-zero; distinguish between "Oversampling Off (true 0-sample latency)" and "Minimum-Phase IIR oversampling (low latency, reported accurately)".
