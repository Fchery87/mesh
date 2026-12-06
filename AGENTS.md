# AGENTS.md

Read this first. It is the source of truth for how to work in this repo. Keep it under about 250 lines; link to `docs/` for anything longer.

## What this is

Mesh is a low-CPU, DAW-agnostic VST3 variable-mu tube leveler for personal studio use on Windows x64, modeled on the Fairchild 670 and UnFairchild 670M architecture with modern studio tools. What matters most right now is building a mathematically sound, phase-safe C++20 DSP core verified by automated measurements before polishing the JUCE 9 UI.

## Stack

- **DSP core:** C++20 standalone library (`mesh_dsp`, zero JUCE dependencies).
- **Plugin shell and UI:** JUCE 9 (Starter tier, free for personal use), targeting Windows x64 VST3 and Standalone.
- **Build tools (verified installed):** Visual Studio 2022 Build Tools (MSVC `14.44.35207` x64), CMake `3.31.6-msvc6`, Ninja `1.12.1`, `clang-format` `19.1.5`, Git `2.45.2`.
- **Analysis and test scripts:** Python `3.11.15` managed via `uv 0.12.3`.
- **Plugin validation:** `pluginval` v2 (not yet installed; to be pinned during scaffold ticket).

## Map

The repo is pre-scaffold; only planning docs exist today. Target layout once Ticket 1 lands:

- `dsp/`: standalone C++20 DSP library (`mesh_dsp`), including `IGainCell` interface and variable-mu engine.
- `plugin/`: JUCE 9 VST3 and Standalone wrapper, parameter tree, state serialization, and HiDPI vector UI.
- `tests/`: C++ unit tests (`mesh_dsp_tests`) and headless render CLI (`mesh_render`).
- `tools/analysis/`: `uv`-managed Python scripts that plot GR curves, step responses, frequency response, THD, aliasing, and phase/null checks.
- `docs/specs/`: feature specifications (source of truth for "done").
- `docs/decisions/`: Architecture Decision Records (ADRs).
- `docs/tickets/`: vertical implementation tickets.

## Commands

Every command here was run and works. Commands marked "not yet configured" wait on the repo scaffold ticket.

Note: `cmake`, `ninja`, `cl`, and `clang-format` live inside Visual Studio 2022 Build Tools and are not on default `PATH`. Initialize `vcvars64.bat` or call the full paths below.

| Task | Command |
|---|---|
| Verify Git | `git --version` (verified: `2.45.2.windows.1`) |
| Verify CMake | `& 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' --version` (verified: `3.31.6-msvc6`) |
| Verify Ninja | `& 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe' --version` (verified: `1.12.1`) |
| Verify clang-format | `& 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin\clang-format.exe' --version` (verified: `19.1.5`) |
| Verify uv / Python | `uv --version; uv python list --only-installed` (verified: `uv 0.12.3`, CPython `3.11.15`) |
| Init MSVC env (cmd) | `"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"` |
| Install | Not yet configured (no `CMakeLists.txt` or `pyproject.toml` yet) |
| Run locally | Not yet configured (Standalone app target added in scaffold ticket) |
| Test (all) | Not yet configured (`ctest` + `uv run` analysis suite added in scaffold ticket) |
| Test (one file) | Not yet configured |
| Lint | Not yet configured (MSVC `/W4 /WX` warnings as errors in CMake) |
| Format | Not yet configured (`clang-format` config added in scaffold ticket) |
| Type check | Handled by C++20 compilation (`/permissive-`) |
| Build | Not yet configured (`cmake --preset release && cmake --build --preset release`) |

## Conventions

- Keep `dsp/` completely independent of JUCE headers so the DSP core builds cleanly as a standalone library and stays portable across frameworks and OSes.
- Never allocate memory, acquire locks, perform file I/O, or call OS APIs on the audio thread (`processBlock` or `mesh_dsp` render calls).
- Flush denormals (FTZ/DAZ) at audio-callback entry and test all DSP paths against NaN, Inf, and denormal inputs.
- Run the entire variable-mu feedback core (gain cell, sidechain tap, rectifier, RC timing network) at the oversampled rate so 0.2 ms attacks stay stable and free of AM sideband aliasing.
- Never sleep or bypass stateful DSP on silent input until all state variables (timing capacitors, output bias sag, transformer state, filter states) decay within epsilon of rest.
- Keep VST3 implementation strictly DAW-agnostic. Never add REAPER-only hacks or use `cockos-effects` identifiers.
- Use `uv` for all Python virtual environments and packages in `tools/analysis/`; never run global `pip install`.
- Use terms from [docs/GLOSSARY.md](docs/GLOSSARY.md) consistently across specs, code, and UI labels.

## Boundaries

Never do these without a human's explicit yes:

- Initialize or push to a remote repository, or merge to the main branch.
- Copy built binaries into `C:\Program Files\Common Files\VST3` or modify system plugin folders.
- Add, remove, or upgrade a dependency (C++ library, JUCE version, Python package, or validation binary) without running `vet-dependency`.
- Commit build directories (`build/`), downloaded SDKs, secrets, credentials, or personal data.
- Copy trademarked hardware names (Fairchild, UnFairchild, Teletronix, LA-2A) or panel artwork into plugin UI, metadata, or public strings.

## Decisions

- [0001: Use JUCE 9 for Windows x64 VST3 over CLAP-first](docs/decisions/0001-juce-9-windows-vst3-over-clap-first.md)
- [0002: Prototype directly in C++20 instead of JSFX](docs/decisions/0002-cpp20-dsp-first-over-jsfx-prototype.md)
- [0003: Oversampled feedback core, transfer-curve 6386 model, and phase-safe parallel path](docs/decisions/0003-oversampled-feedback-core-and-phase-safe-parallel.md)

## Shipwright settings

- Specs live in: `docs/specs/`
- Tickets live in: `docs/tickets/`
- Decisions live in: `docs/decisions/`
- Glossary: `docs/GLOSSARY.md`
- Handoffs and retros: `docs/handoffs/`, `docs/retros/`
- Main branch: `main`
- Sync style: rebase
- Agents may merge their own PRs: no
- Parallel lanes: up to 3

## Lessons

- Invoke CMake, Ninja, `cl.exe`, and `clang-format` via VS 2022 Build Tools (`vcvars64.bat` or full paths), because none of them are on the default Windows `PATH`. (2026-12-05)
- Use `uv` (CPython 3.11.15) instead of `py` or `python`, because `py` reports no system Python installed on this machine. (2026-12-05)
