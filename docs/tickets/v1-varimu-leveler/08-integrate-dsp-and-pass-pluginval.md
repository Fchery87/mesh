# 08: Wire complete mesh_dsp engine into JUCE 9 processor and pass pluginval v2

Spec: [v1-varimu-leveler.md](../../specs/v1-varimu-leveler.md#6-daw-agnostic-vst3-robustness-and-audio-thread-safety)
Blocked by: 06, 07
Size: medium

## Goal

Connect every control, bus, meter, and quality mode of the finished `mesh_dsp` engine into `MeshAudioProcessor` and prove full DAW-agnostic VST3 compliance with `pluginval` v2 strictness 10 and golden-WAV regression tests.

## Done when

- [ ] Every VST3 parameter, Control Gang synchronization, Level-Match one-shot trigger (writing computed trim to `Output`), Render Oversampling switch (`isNonRealtime()`), and `PreSonus::IGainReductionInfo` readout is wired end-to-end to `mesh_dsp`.
- [ ] `mesh_plugin_tests` verifies against the live DSP engine: Mix = 0% and True Bypass null < -120 dBFS across all OS/Phase modes, `getLatencySamples()` matches measured delay within spec tolerances for every OS/Phase combination, External Sidechain keys GR cleanly (and produces 0 dB GR when disconnected/silent), Level-Match hits +/- 0.5 LU on -18 LUFS pink noise, and bit-identical offline renders with identical Unit Seed.
- [ ] `pluginval` v2 is vetted via `vet-dependency`, pinned, and wired into a repeatable test script/CTest target.
- [ ] `pluginval validate --strictness-level 10` passes on `build/.../Mesh.vst3` with zero errors across Mono and Stereo layouts, sample rates 44.1 to 192 kHz, buffer sizes 1 to 4096, state restore, and automation fuzzing.
- [ ] `pluginval test` golden-WAV acceptance tests pass deterministically on `Mesh.vst3`.
- [ ] Unhappy path handled: host-driven NaN/Inf/denormal audio blocks, rapid block-boundary automation of all automatable parameters, and mid-stream `setNonRealtime` toggles produce zero crashes, zero audio-thread allocations, and finite click-free output.
- [ ] `AGENTS.md` Commands table is updated with the verified `pluginval` command, and the full check suite passes.

## Notes

- Files likely touched: `plugin/src/PluginProcessor.cpp`, `tests/plugin/plugin_tests.cpp`, `tests/golden/...`, `AGENTS.md`.
- Test seams: `mesh_plugin_tests` + `pluginval` v2 (`validate` and `test`).
