# AGENTS.md

Read this first. It is the source of truth for how to work in this repo. Keep it under about 250 lines; link to `docs/` for anything longer.

Use the nearest AGENTS.md for local conventions. Root boundaries apply throughout the repo.

## What this is

Mesh is a low-CPU, DAW-agnostic VST3 variable-mu tube leveler for personal studio use on Windows x64, modeled on the Fairchild 670 and UnFairchild 670M architecture with modern studio tools. The standalone C++20 DSP core (`mesh_dsp`) and JUCE 9 Precision Slate plugin shell/UI are verified by automated C++, Python analysis, and `pluginval` suites.

## Stack

- **DSP core:** C++20 standalone library (`mesh_dsp`, zero JUCE dependencies).
- **Plugin shell and UI:** JUCE 9.0.6 (Starter commercial tier, free under US$20,000 annual revenue/funding), targeting Windows x64 VST3 and Standalone.
- **Build tools (verified installed):** Visual Studio 2022 Build Tools (MSVC `14.44.35207` x64), CMake `3.31.6-msvc6`, Ninja `1.12.1`, `clang-format` `19.1.5`, Git `2.45.2`.
- **Analysis and test scripts:** Python `3.11.15` managed via `uv 0.12.3`.
- **Plugin validation:** `pluginval` v1.0.4 (pinned with SHA-256 in `scripts/run-pluginval.ps1`).

## Map

The scaffold landed in Ticket 01 and the JUCE shell in Ticket 07: `dsp/`, `plugin/`, `tests/`, and `tools/analysis/` exist and build.

- `dsp/`: standalone C++20 DSP library (`mesh_dsp`), including the `IGainCell` interface, variable-mu engine, the Off/2x/4x/8x minimum-phase/linear-phase oversampler, the transformer/output tone chain, and the stereo/M-S + sidechain routing layer.
- `plugin/`: JUCE 9 VST3 and Standalone wrapper (`mesh_plugin_core`), parameter tree, versioned state/presets/A-B/Undo, PreSonus GR extension, the `PluginEditor` UI (Precision Slate), and factory presets. `plugin/src/ui/` holds vector controls, the 60 Hz telemetry panel, the setup Drawer and the studio look.
- `tests/`: C++ unit tests (`mesh_dsp_tests`), headless render CLI (`mesh_render`), headless JUCE processor suite (`mesh_plugin_tests`), and the JUCE-free guard.
- `third_party/doctest/`: vendored MIT single-header test framework (pinned `v2.5.3`).
- `tools/analysis/`: `uv`-managed Python scripts that plot GR curves, step responses, frequency response, THD, aliasing, and phase/null checks.
- `docs/specs/`: feature specifications (source of truth for "done").
- `docs/decisions/`: Architecture Decision Records (ADRs).
- `docs/tickets/`: vertical implementation tickets.

## Architecture and data

- **UI design** — Follow Precision Slate in `docs/DESIGN.md` for Ticket 09 and its approved variant A in `plugin/prototype/ui-prototypes.html`. Keep additions to this design in the same document.
- **Layers** — The JUCE processor reads host parameters and drives the standalone engine. Audio processing stays in the DSP library.
- **UI** — `plugin/src/PluginEditor.cpp` lays out the Precision Slate panel; `plugin/src/ui/` holds the vector controls, the 60 Hz telemetry and the setup Drawer. The editor only reads atomics written by `processBlock`; never paint or allocate from the audio thread.
- **Data shapes** — `dsp/include/mesh_dsp/params.h` defines ChannelParams, GlobalParams, EngineConfig and EngineParams. Host controls live in `plugin/src/ParameterLayout.cpp`.
- **State changes** — `plugin/src/PluginProcessor.cpp` writes and checks stateVersion 1. Cover saved-state compatibility before changing parameter IDs or the version.
- **Units** — Input and output gains use dB. Threshold and bias use a 0–10 scale. Audio buffers are planar.
- **Example to copy** — Follow a gain control from ParameterLayout through the processor's engine_.setParams call to `dsp/include/mesh_dsp/mesh_engine.h`. Exercise host behavior in `tests/plugin/plugin_tests.cpp`.

## Commands

2026-12-11 spot check. Release mesh_dsp_tests passed on an isolated rerun. The first run passed 102 of 103 cases because the CPU benchmark measured 1.02671% against a 1% limit. Other verification notes below reflect earlier runs.

`scripts\cmake-vs.cmd` and `scripts\ctest-vs.cmd` locate VS 2022 Build Tools, call `vcvars64.bat`, and then run CMake/CTest, so no separate shell setup is needed.

Note: `cmake`, `ninja`, `cl`, and `clang-format` live inside Visual Studio 2022 Build Tools and are not on default `PATH`. Initialize `vcvars64.bat` or call the full paths below.

| Task | Command |
|---|---|
| Verify Git | `git --version` (verified: `2.45.2.windows.1`) |
| Verify CMake | `& 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' --version` (verified: `3.31.6-msvc6`) |
| Verify Ninja | `& 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe' --version` (verified: `1.12.1`) |
| Verify clang-format | `& 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin\clang-format.exe' --version` (verified: `19.1.5`) |
| Verify uv / Python | `uv --version; uv python list --only-installed` (verified: `uv 0.12.3`, CPython `3.11.15`) |
| Init MSVC env (cmd) | `"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"` |
| Install Python deps | `uv sync --project tools/analysis --locked` (verified; creates `tools/analysis/.venv`) |
| Build (debug) | `scripts\cmake-vs.cmd --build --preset debug` (verified) |
| Build (release) | `scripts\cmake-vs.cmd --build --preset release` (verified) |
| Configure + build + test | `scripts\cmake-vs.cmd --workflow --preset release` (verified; also `debug`) |
| Test (all) | `scripts\ctest-vs.cmd --preset debug` (verified; 103 DSP cases, 25 JUCE processor/UI cases, 17/17 CTest tests in debug and release, including pluginval, the Python analysis and full-report gates) |
| Test (one) | `scripts\ctest-vs.cmd --preset release -R mesh_dsp_tests` (see CPU benchmark note above, also supports `-R mesh_plugin_tests` and `-R mesh_pluginval`) |
| Plugin build outputs | `build\<preset>\plugin\Mesh_artefacts\<config>\VST3\Mesh.vst3` and `...\Standalone\Mesh.exe` (verified; JUCE is fetched into `build/<preset>/_deps`) |
| Validate VST3 (pluginval) | `powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run-pluginval.ps1 -Configuration release` (verified; pluginval v1.0.4 pinned with SHA-256, strictness 10, 44.1-192 kHz, buffers 1-4096) |
| Python tests | `uv run --project tools/analysis --locked --group dev pytest -q tools/analysis/tests` (verified; 8 passed, 2 skipped without a renderer) |
| Analysis suite | `uv run --project tools/analysis --locked python tools/analysis/analyze.py --outdir build/analysis` (verified; writes `build/analysis/report.md`, `build/analysis/report.json`, 7 PNGs) |
| Run the render CLI | `build\release\tests\mesh_render.exe --signal sine --out build\sine.wav` (verified) |
| Format | `& 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin\clang-format.exe' -i dsp/include/mesh_dsp/*.h dsp/src/*.cpp plugin/src/*.h plugin/src/*.cpp plugin/src/ui/*.h plugin/src/ui/*.cpp tests/dsp/*.cpp tests/render/*.h tests/render/*.cpp tests/plugin/*.cpp` (verified) |
| Lint / type check | Handled by the build: MSVC `/W4 /WX /permissive- /fp:precise` C++20 |

## Conventions

- Keep `dsp/` completely independent of JUCE headers so the DSP core builds cleanly as a standalone library and stays portable across frameworks and OSes.
- Never allocate memory, acquire locks, perform file I/O, or call OS APIs on the audio thread (`processBlock` or `mesh_dsp` render calls).
- `mesh_dsp::process` takes one contiguous pointer per channel (planar). WAV data is interleaved, so always go through `mesh_render::processInterleaved`; never hand an interleaved buffer to the planar API.
- Flush denormals (FTZ/DAZ) at audio-callback entry and test all DSP paths against NaN, Inf, and denormal inputs.
- Run the entire variable-mu feedback core (gain cell, sidechain tap, rectifier, RC timing network) at the oversampled rate so 0.2 ms attacks stay stable and free of AM sideband aliasing.
- Never sleep or bypass stateful DSP on silent input until all state variables (timing capacitors, output bias sag, transformer state, filter states) decay within epsilon of rest.
- Keep VST3 implementation strictly DAW-agnostic. Never add REAPER-only hacks or use `cockos-effects` identifiers.
- Use `uv` for all Python virtual environments and packages in `tools/analysis/`; never run global `pip install`.
- Use terms from [docs/GLOSSARY.md](docs/GLOSSARY.md) consistently across specs, code, and UI labels.
- Analysis metrics report `ok` only when a spec threshold exists and passes. Features that do not exist yet are `baseline`; comparisons without a threshold are `info`. Probe the renderer instead of assuming a capability.

## Boundaries

Never do these without a human's explicit yes:

- Initialize a remote repository.
- Push to a remote or merge to main outside the Autopilot authorization below. Direct pushes to main always require approval.
- Copy built binaries into `C:\Program Files\Common Files\VST3` or modify system plugin folders.
- Add, remove, or upgrade a dependency (C++ library, JUCE version, Python package, or validation binary) without running `vet-dependency`.
- Commit build directories (`build/`), downloaded SDKs, secrets, credentials, or personal data.
- Copy trademarked hardware names (Fairchild, UnFairchild, Teletronix, LA-2A) or panel artwork into plugin UI, metadata, or public strings.

## Decisions

- [0001: Use JUCE 9 for Windows x64 VST3 over CLAP-first](docs/decisions/0001-juce-9-windows-vst3-over-clap-first.md)
- [0002: Prototype directly in C++20 instead of JSFX](docs/decisions/0002-cpp20-dsp-first-over-jsfx-prototype.md)
- [0003: Oversampled feedback core, transfer-curve 6386 model, and phase-safe parallel path](docs/decisions/0003-oversampled-feedback-core-and-phase-safe-parallel.md)
- [0004: Phase 0 ADAA experiment on the output stage (dropped)](docs/decisions/0004-adaa-experiment.md)

## Shipwright settings

Use Shipwright for this project. For work involving data or several tickets, run `design-solution` after `write-spec` and before `cut-tickets`. Record the design in the spec. For changes to permissions, money, personal data, storage, public interfaces or security, get approval on a short plan before implementation and include `security-pass` in review.

- Specs live in: `docs/specs/`
- Tickets live in: `docs/tickets/`
- Decisions live in: `docs/decisions/`
- Glossary: `docs/GLOSSARY.md`
- Handoffs and retros: `docs/handoffs/`, `docs/retros/`
- Main branch: `main`
- Sync style: rebase
- Autopilot: on
- Autopilot cap: off
- Parallel lanes: up to 3

For new or reshaped screens, use `prototype-ui` before implementation. Honor the approved design. Inherit established patterns or follow a specific brief directly. Explore distinct clickable options when requested or the direction is undecided. Only explore pauses for selection, including in Autopilot. Record the source in the spec or ticket. Apply the modern AAA quality bar. Let the brief, approved brand and audience guide the visual style. Verify changed screens and accessibility with `ui-check`.

## Autopilot

For a sequential multi-ticket build, start Shipwright `autopilot` by default. Announce the scope first. A single ticket requires an explicit autopilot request. Parallel work uses `run-lanes` with human review.

Starting an autopilot build authorizes commits, pushes to its ticket branches, PR creation, squash merges of eligible tickets and deletion of those branches after confirmed merge. This replaces the previous manual approval requirement only for these steps. Keep all other project boundaries and host protections. Risky changes still require plan approval and a separate merge approval.

Work in dependency order from current main. Run `build-ticket`, `verify-live` as applicable, `ui-check` for screen changes, `review-change`, `security-pass` where required and `ship-it`. Mark the ticket done in its PR. Merge only when the latest reviewed commit is current with main and every check passes. Never bypass checks or force-push. If CI is absent, run the full suite on the synced branch immediately before merging and disclose that no CI ran. Verify main and post-merge checks before starting the next ticket.

- "Pause autopilot" stops before the next merge. Leave the PR open. "Resume autopilot" rechecks the gates before continuing.
- "Build these tickets with autopilot off" requires manual merge approval for this run. The next build uses the project default.
- Record the check and observed result for each required criterion in the ticket or PR. Resolve missing checks, unexplained test coverage loss and unverified criteria before merging. Prefer a fresh reviewer for substantive work when authorized and available. Disclose self-review.
- Follow Shipwright's Autopilot recovery instructions. Keep the temporary checkpoint in worktree-local Git metadata. On resume, reconcile it with Git, PRs and checks before repeating any action.
- Stop for blockers, flaky checks, unresolved code conflicts or Shipwright's repair limits (three identical failing pushes, a repeated failure cycle without progress, eight unsuccessful repairs per ticket or about 45 minutes without measurable progress). Commits alone do not reset the timer. Save the build report in the handoffs folder on pause, stop or completion.
- "Roll back the last ticket" invokes `rollback` through a revert PR. Confirm the target and follow the risk gates.

## Lessons

- Invoke CMake, Ninja, `cl.exe`, and `clang-format` via VS 2022 Build Tools (`vcvars64.bat` or full paths), because none of them are on the default Windows `PATH`. (2026-12-05, scope: repo, review: 2027-06-11)
- Use `uv` (CPython 3.11.15) instead of `py` or `python`, because `py` reports no system Python installed on this machine. (2026-12-05, scope: repo, review: 2027-06-11)
- The first `plugin/` configure downloads JUCE into `build/<preset>/_deps/` (network required); keep `build/` out of git and reuse the fetched tree. (2026-12-11, scope: repo, review: 2027-06-11)
- Compile JUCE-facing targets with `/WX-` (warnings visible, not fatal), because `mesh_dsp`'s `/W4 /WX` propagates into external JUCE headers. (2026-12-11, scope: repo, review: 2027-06-11)
- pluginval is pinned to v1.0.4 with the release SHA-256 in `scripts/run-pluginval.ps1`; "pluginval v2" in the ticket is not an existing release. (2026-12-11, scope: repo, review: 2027-06-11)
- Apply smoothed gain every block; only multiplying while a smoother chases its target silently drops static Input/Output trims. (2026-12-11, scope: repo, review: 2027-06-11)
- Never call `triggerAsyncUpdate()` from `processBlock()`, `setNonRealtime()`, or `parameterChanged()`, and never call `apvts_.replaceState()` inside user-facing preset loads (it clears `UndoManager` history); bridge audio-to-UI state with lock-free atomics polled on a message-thread `juce::Timer`, and apply presets in-place under one Undo transaction skipping preserved and unchanged parameters. (2026-12-12, scope: plugin, review: 2027-06-12)
- Keep `TimingNetwork::OnePole` state in `double` at oversampled rates (384 kHz–1.536 MHz) so float32 rounding cannot stall slow release decay, and keep DC-cancellation approximations identical between scalar/rest and SIMD paths. (2026-12-12, scope: dsp, review: 2027-06-12)
- Always run an independent `review-change` + `security-pass` before closing a ticket; both v1 remediation passes surfaced real concurrency, state-sanitization, and UI-cache edge cases missed by initial unit tests. (2026-12-12, scope: repo, review: 2027-06-12)
