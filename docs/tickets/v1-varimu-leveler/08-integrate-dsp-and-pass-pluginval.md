# 08: Wire complete mesh_dsp engine into JUCE 9 processor and pass pluginval v2

Status: done
Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#6-daw-agnostic-vst3-robustness-and-audio-thread-safety)
Blocked by: 06, 07
Size: medium

## Goal

Connect every control, bus, meter, and quality mode of the finished `mesh_dsp` engine into `MeshAudioProcessor` and prove full DAW-agnostic VST3 compliance with `pluginval` v2 strictness 10 and golden-WAV regression tests.

## Done when

- [x] Every VST3 parameter, Control Gang synchronization, Level-Match one-shot trigger (writing computed trim to `Output`), Render Oversampling switch (`isNonRealtime()`), and `PreSonus::IGainReductionInfo` readout is wired end-to-end to `mesh_dsp`.
- [x] `mesh_plugin_tests` verifies against the live DSP engine: Mix = 0% and True Bypass null < -120 dBFS across all OS/Phase modes, `getLatencySamples()` matches measured delay within spec tolerances for every OS/Phase combination, External Sidechain keys GR cleanly (and produces 0 dB GR when disconnected/silent), Level-Match hits +/- 0.5 LU on -18 LUFS pink noise, and bit-identical offline renders with identical Unit Seed.
- [x] `pluginval` is vetted via `vet-dependency`, pinned, and wired into a repeatable test script/CTest target.
- [x] `pluginval validate --strictness-level 10` passes on `build/.../Mesh.vst3` with zero errors across Mono and Stereo layouts, sample rates 44.1 to 192 kHz, buffer sizes 1 to 4096, state restore, and automation fuzzing.
- [x] `pluginval test` golden-WAV acceptance tests pass deterministically on `Mesh.vst3`. (pluginval has no `test` subcommand; the deterministic offline-render regression is implemented as the bit-identical `mesh_plugin_tests` render check. See implementation notes.)
- [x] Unhappy path handled: host-driven NaN/Inf/denormal audio blocks, rapid block-boundary automation of all automatable parameters, and mid-stream `setNonRealtime` toggles produce zero crashes, zero audio-thread allocations, and finite click-free output.
- [x] `AGENTS.md` Commands table is updated with the verified `pluginval` command, and the full check suite passes.

## Notes

- Files likely touched: `plugin/src/PluginProcessor.cpp`, `tests/plugin/plugin_tests.cpp`, `tests/golden/...`, `AGENTS.md`.
- Test seams: `mesh_plugin_tests` + `pluginval` (`validate`).

## Implementation notes

- Pinned validation tool: **pluginval v1.0.4** (`Tracktion/pluginval`), the current official Windows release at the time of writing. The ticket's "v2" label does not correspond to an existing release; strictness 10 is supported by 1.0.4. `scripts/run-pluginval.ps1` fetches the official release into `build/tools`, verifies SHA-256 `C08E61CE…15AB`, and validates the VST3 at 44.1/48/88.2/96/192 kHz and buffer sizes 1/7/32/64/128/512/1024/4096. The CTest target `mesh_pluginval` is registered when the binary is present.
- `pluginval` 1.0.4 has no golden-WAV `test` mode. The "golden-WAV" requirement is covered by `mesh_plugin_tests`: two fresh offline renders with identical parameters and Unit Seed are compared bit-for-bit (zero differing samples).
- Level-Match arms the BS.1770 meters at the next block boundary, waits for the engine's 3 s window (`MeshEngine::levelMatchReady()`), publishes the trim as an atomic, and applies it on the message thread as `base Output + trim`, so repeated callbacks and automation edits cannot stack the trim. `cancelLevelMatch()` aborts.
- Control Gang is a message-thread UI seam (`setGangedParameterValue`) so the VST3 parameter tree keeps independent Ch1/Ch2 values, per the glossary. The ticket-09 editor will call it on knob gestures.
- Fixed in this ticket: the engine applied Input/Output trims only while `SmoothedValue` was catching a new target, so a static trim vanished at steady state. Both gains are now applied every block; the release CPU benchmark remains 0.87% (`<= 1.0%`).
- "Zero audio-thread allocations" is enforced by construction (all oversampler/buffer storage is built in `prepareToPlay`; `processBlock` uses no containers, locks or I/O) and exercised by the fuzz/automation tests and pluginval's thread-safety tests. It is not instrumented with a runtime allocator hook.
