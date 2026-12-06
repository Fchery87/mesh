# 0004: Phase 0 ADAA experiment on the output stage

Status: experiment complete — **ADAA dropped** (seam kept, default off)
Date: 2026-12-06
Related: ticket 05, ADR 0003

## Question

Does 1st-order antiderivative antialiasing (ADAA) on the tube output stage let
2x oversampling approach the -90 dBFS alias target more cheaply than the 4x
direct path?

## Method

- `EngineConfig::outputAdaa` selects a 1st-order ADAA path in
  `TubeOutputStage`. The antiderivative of the static transfer
  `tanh(drive*x + bias)` is evaluated with a tabulated `log(cosh)`, and the
  classic `(G(x[n]) - G(x[n-1]))/(x[n] - x[n-1])` quotient is used with a
  midpoint fallback for near-equal samples.
- Test signal: 10 kHz sine at -6 dBFS, 15 dB static GR, THD/Color = 100%,
  minimum-phase, 2 seconds at 48 kHz. The residual is measured after removing
  the 10 kHz fundamental and its in-band 20 kHz 2nd harmonic, skipping the
  first 0.5 s of converter/saturation settling.

## Result (dBFS alias floor, lower is better)

| Oversampling | Direct | 1st-order ADAA |
|---|---:|---:|
| 2x | -78.9 | -60.4 |
| 4x | **-97.4** | -62.8 |

The 4x direct path meets the -90 dBFS target (-97.4). ADAA made the floor
**worse** at both rates.

## Why it was dropped

1. The output stage's bias is not static: the slow bias sag deliberately moves
   the operating point. The static antiderivative `G(x)` is therefore only
   approximately valid across the sample pair, and the ADAA quotient injects
   error instead of cancelling it.
2. The added `log(cosh)` table lookup and division raise CPU, which is already
   the tightest ticket-05 constraint.
3. 4x direct already clears the spec target with margin.

## Decision

Keep the direct memoryless path as the production choice. Retain the opt-in
`--adaa` / `EngineConfig::outputAdaa` seam for a future 2nd-order or
sag-aware formulation, but default it off. 2x remains outside the -90 dBFS
aliasing claim; 4x is the documented aliasing baseline.
