# 01: Scaffold CMake, standalone mesh_dsp, render CLI, and Python analysis rig

Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#test-seams)
Blocked by: none
Size: medium

## Goal

Establish the build, test, and measurement foundation so every subsequent DSP and plugin ticket can compile with strict warnings, run headless CTest checks, and generate quantitative audio plots in one command.

## Done when

- [x] `.gitignore` (excluding `build/`, downloaded SDKs, Python `.venv/`, IDE temp files) and `.clang-format` exist at the repo root.
- [x] `CMakeLists.txt` and `CMakePresets.json` configure and build cleanly with Visual Studio 2022 Build Tools (CMake 3.31 + Ninja + MSVC `/W4 /WX /permissive-` C++20) in both `debug` and `release` presets.
- [x] `dsp/` compiles as a standalone static library `mesh_dsp` with zero JUCE headers, defining the oversampled stereo-pair `IGainCell` interface, common parameter structs, and a passthrough `MeshEngine` stub.
- [x] `tests/mesh_dsp_tests` builds and passes via `ctest`, verifying passthrough parity, FTZ/DAZ helper behavior, and NaN/Inf/denormal input sanitization on the stub.
- [x] `tests/mesh_render` CLI renders generated WAV signals (sine, step burst, sweep, pink noise, silence, or input WAV file) through `mesh_dsp` with CLI parameter flags and writes stereo float32 WAV output.
- [x] `tools/analysis/` is initialized as a `uv`-managed Python 3.11 project (all packages vetted with `vet-dependency` and locked in `uv.lock`) with `analyze.py` able to compute and plot static GR curve, step attack/release times, frequency response, THD/FFT spectrum, aliasing floor, parallel magnitude ripple, Delta null, and optional drop-in WAV comparisons.
- [x] Unhappy path handled: `mesh_render` and `analyze.py` exit with clear non-zero errors on missing/corrupt WAV files or invalid CLI arguments without crashing.
- [x] `AGENTS.md` Commands table is updated with the verified build, test, format, and analysis commands run in this session.
- [x] Tests cover each item above and the full check suite passes.

## Evidence (2026-12-05)

- Debug and Release: `scripts\cmake-vs.cmd --workflow --preset <debug|release>` -> configure + build with `/W4 /WX /permissive- /fp:precise`, 8/8 CTest tests pass in both.
- `mesh_dsp_tests`: 13 cases / 1179 assertions cover bit-exact stereo and mono passthrough, null/zero-size safety, the installed-gain-cell seam (including mono dual-mono and detector-link forwarding), FTZ+DAZ enable/restore, subnormal-result flushing, and NaN/Inf/subnormal sanitation.
- `mesh_dsp_no_juce` CTest fails the suite if any `dsp/` source mentions JUCE.
- `mesh_render`: sine, step, sweep, pink, silence, and `--in <wav>` renders verified; corrupt WAV -> exit 3, missing WAV -> exit 3, out-of-range `--rate` -> exit 2, unknown signal -> exit 2.
- `analyze.py`: writes `report.md`, `report.json`, and 7 PNGs; missing renderer -> exit 1. Three metrics are marked `baseline` because the engine is still a passthrough (no gain reduction to measure yet).
- Dependencies vetted: numpy 2.4.6, scipy 1.17.1, matplotlib 3.11.2, soundfile 0.14.0 (all permissive, upstream repos); doctest v2.5.3 vendored (MIT, SHA256 pinned in `third_party/doctest/VENDORED.md`).


## Notes

- Files likely touched: `.gitignore`, `.clang-format`, `CMakeLists.txt`, `CMakePresets.json`, `dsp/include/mesh_dsp/...`, `dsp/src/...`, `tests/dsp/...`, `tests/render/...`, `tools/analysis/pyproject.toml`, `tools/analysis/analyze.py`, `AGENTS.md`.
- Test seam: `mesh_dsp_tests` (CTest) and `mesh_render` + `uv run tools/analysis/analyze.py`.
- Known trap: CMake, Ninja, `cl.exe`, and `clang-format` are inside VS 2022 Build Tools and not on default `PATH`; document exact invocation via `vcvars64.bat`.
- Run `vet-dependency` before adding any C++ test library (e.g., Catch2/doctest) or Python packages (`numpy`, `scipy`, `matplotlib`, `soundfile`).
