# 0002: Prototype directly in C++20 instead of JSFX

Status: accepted
Date: 2026-12-05

## Context

The initial research draft ([Tube Leveler Build Plan.md](../../Tube%20Leveler%20Build%20Plan.md)) proposed spending 3 to 4 weeks building a full prototype in REAPER's JSFX (EEL2) and then 3 to 4 weeks porting it to C++20 and matching outputs within -80 dB. Mesh is now explicitly DAW-agnostic and VST3-first, not REAPER-centric.

## Decision

Skip JSFX completely. Build the DSP directly in a standalone **C++20 library (`mesh_dsp`)** paired with a headless CLI renderer (`mesh_render`) and Python analysis scripts (`tools/analysis/`) for fast measurement and voicing, plus a minimal JUCE 9 Standalone/VST3 shell for live listening.

## Options considered

1. **C++20 DSP core + headless render CLI + Python plots:** Single implementation from day one, native SIMD, fast CTest feedback loop, exact parity between offline measurements and the shipped VST3. Slightly slower edit-compile cycle than live-scripted JSFX (seconds per incremental Ninja build).
2. **JSFX prototype then C++ port:** Zero compile time for ear-tuning inside REAPER. Forces writing the nonlinear tube/transformer/timing DSP twice, lacks SIMD and proper data structures in EEL2, ties voicing to REAPER, and wastes time chasing numeric parity across two languages.

## Consequences

- Cuts an entire rewrite phase and removes REAPER coupling from development.
- Every DSP tweak can be verified in seconds against automated plots (GR curve, 10 step responses, THD vs GR, aliasing floor, parallel phase) before opening a DAW.
- Incremental C++ rebuild speed matters, so we use Ninja and keep `mesh_dsp` cleanly separated from JUCE compilation units.
