# 01: Scaffold CMake, standalone mesh_dsp, render CLI, and Python analysis rig

Status: done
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

- Debug and Release: `scripts\cmake-vs.cmd --workflow --preset <debug|release>` -> configure + build with `/W4 /WX /permissive- /fp:precise`, 13/13 CTest tests pass in both.
- `mesh_dsp_tests`: 25 cases / 3546 assertions cover bit-exact stereo and mono passthrough, null/zero-size safety, the installed-gain-cell seam (mono dual-mono, detector-link forwarding, FTZ active inside `process`, oversized blocks chunked), FPU state restore, FTZ+DAZ enable/restore, subnormal-result flushing, DAZ-proof NaN/Inf/subnormal sanitation, the interleaved-to-planar pipeline, and the WAV parser/writer (PCM16/24/float32/extensible round-trips, truncation, bad channels/rate/bit depth, non-frame-aligned data).
- `mesh_dsp_no_juce` CTest fails the suite if any `dsp/` source includes a JUCE header or uses `juce::`, while ignoring comments (both cases verified by hand).
- `mesh_analysis_unit`: 8 Python tests cover dB helpers, envelope level, sub-millisecond attack resolution, 63.2% release recovery, and the guards that abort on silent or non-finite renders.
- `mesh_analysis_selftest`: renders a step through the reference gain cell (`mesh_render --cell rc1`) and asserts the rig recovers its known trajectory: measured 0.208 ms attack, 300.04 ms release, 10.00 dB steady GR against the 0.2 ms / 0.3 s / 10 dB target.
- `mesh_render`: sine, step, sweep, pink, silence, and `--in <wav>` renders verified; exit codes asserted by CTest (2 usage, 3 I/O), including corrupt input and an oversized-render guard. Engine flags print a warning because the passthrough engine does not apply them yet; signal-shaping flags warn when combined with `--in`; pink `--db` is an RMS level and is rejected above -12 dBFS where its crest factor would clip.
- `analyze.py`: writes `report.md`, `report.json`, and 7 PNGs. It probes the renderer for each capability and reports 6 metrics as `baseline` because gain reduction, mix, delta and oversampling do not exist yet; only measurable metrics (`ok` with a spec threshold) are asserted. A silent renderer, a non-finite render, or an unwritable `--outdir` aborts with exit 1.
- Dependencies vetted: numpy 2.4.6, scipy 1.17.1, matplotlib 3.11.2, soundfile 0.14.0 (all permissive, upstream repos); doctest v2.5.3 vendored (MIT, SHA256 pinned in `third_party/doctest/VENDORED.md`).
- Independent review (of `2930e4f`) findings were resolved: interleaved/planar render corruption, metrics reporting `ok` without a measurable subsystem, step timing measured by envelope difference across a 60 dB step (now a per-sample wet/dry gain ratio with latency alignment, validated end to end by the `--test-cell rc1` reference cell), no FTZ at entry, ambiguous prepare-rate contract, silent no-op flags, crash-unsafe oversized I/O, `WILL_FAIL`-only CLI tests, and a JUCE guard that missed real includes.


## Notes

- Files likely touched: `.gitignore`, `.clang-format`, `CMakeLists.txt`, `CMakePresets.json`, `dsp/include/mesh_dsp/...`, `dsp/src/...`, `tests/dsp/...`, `tests/render/...`, `tools/analysis/pyproject.toml`, `tools/analysis/analyze.py`, `AGENTS.md`.
- Test seam: `mesh_dsp_tests` (CTest) and `mesh_render` + `uv run tools/analysis/analyze.py`.
- Known trap: CMake, Ninja, `cl.exe`, and `clang-format` are inside VS 2022 Build Tools and not on default `PATH`; document exact invocation via `vcvars64.bat`.
- Run `vet-dependency` before adding any C++ test library (e.g., Catch2/doctest) or Python packages (`numpy`, `scipy`, `matplotlib`, `soundfile`).

## Follow-ups (not in ticket 01)

- Step timing covers RC1 only. Loop all 10 Time Constant positions with a tail of at least 5x the target release once the timing network honors `--time` (ticket 03).
- THD reports `info` until the rig renders 2, 6 and 15 dB GR and asserts strict monotonicity; locate those input levels from the static curve once `VarMuCell` exists (ticket 02).
- Capability probes are coarse (`--threshold 10` at -12 dBFS, exact array equality). Strengthen them or add `mesh_render --capabilities` before relying on them for pass/fail (ticket 04).
- Parallel ripple is an envelope proxy until Mix exists; then measure the wet/dry magnitude response the spec constrains to +/- 0.1 dB.
- Assert that a mono block reaches the cell as identical samples on both channels, not only that channel 0 comes back correct.
