# 0001: Use JUCE 9 for Windows x64 VST3 over CLAP-first

Status: accepted
Date: 2026-12-05

## Context

Mesh is a personal studio plugin built for Windows x64, with VST3 as the required format across multiple DAWs and no plans for commercial distribution. We need reliable VST3 host compatibility, a Standalone target for fast local testing outside a DAW, and a resizable HiDPI vector UI without building a custom windowing and graphics layer from scratch.

## Decision

Wrap a framework-independent C++20 DSP library (`mesh_dsp`) in **JUCE 9.0.6** (Starter commercial tier, free under US$20,000 annual revenue/funding) to build Windows x64 VST3 and Standalone targets. Keep all DSP code free of JUCE headers so macOS, Linux, AU, or CLAP targets can be added later without rewriting the engine.

## Options considered

1. **JUCE 9.0.6 (Starter commercial tier):** Mature, battle-tested VST3 support across DAWs, built-in Standalone target, and complete HiDPI vector UI toolkit out of the box. Free under US$20,000 annual revenue/funding; requires a paid licence or AGPLv3 above that. Native CLAP support is still rolling out via AudioProcessor v2.
2. **CLAP-first with `free-audio/clap-wrapper`:** Zero framework license fees, first-class CLAP, and MIT-licensed wrapping to VST3 and AUv2. Requires adopting and wiring a separate cross-platform UI toolkit (such as Visage, NanoVG, or Skia), adding weeks of GUI plumbing for a personal VST3-first build.
3. **iPlug2:** Permissive zlib-style license and native CLAP/VST3 support. Smaller community and less mature cross-platform CMake tooling than JUCE.

## Consequences

- VST3 host compatibility, state serialization, parameter automation, and HiDPI vector UI come from a single well-documented framework.
- Keeping `dsp/` strictly JUCE-free prevents lock-in; switching to `clap-wrapper` or adding CLAP later stays cheap.
- We must pin the exact JUCE 9 git tag/commit in CMake (`FetchContent` or submodule) and re-vet before upgrading. Pinned candidate: tag `9.0.6`, commit `654bdbc7a9db0dae90849b44abe91f339e9f0768` (2026-11-19), from `github.com/juce-framework/JUCE`.
- If Mesh is ever sold commercially above $20k/yr, we must either buy a JUCE Indie/Pro license or migrate the shell to `clap-wrapper`.
