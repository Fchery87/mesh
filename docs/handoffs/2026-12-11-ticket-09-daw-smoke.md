# Ticket 09 live DAW smoke test

Date: 2026-12-11
Build: `build\release\plugin\Mesh_artefacts\Release\VST3\Mesh.vst3` and
`...\Standalone\Mesh.exe`
Design: [DESIGN.md](../DESIGN.md) (Precision Slate, prototype variant A)

This is the human checklist that cannot be automated. Run it on the studio
machine, in each DAW used for mixing, before calling the UI done.

## Install

- [ ] Scan `build\release\plugin\Mesh_artefacts\Release\VST3` (do not copy into
      `C:\Program Files\Common Files\VST3` unless approved).
- [ ] Confirm the plug-in appears as **Mesh** with code `Msh1`.
- [ ] Open the editor and confirm the full Precision Slate panel appears (no
      generic editor).

## Standalone

- [ ] Launch `Mesh.exe`; the editor opens at 100% with no clipped controls.
- [ ] Configure an audio device in Options; confirm the VU meters move and the
      GR trace/transfer dot respond.
- [ ] Toggle SETUP; the window grows to the 136 px Drawer without clipping.
- [ ] Resize between 75% and 200%; the panel scales sharply with no overlap.

## Per-DAW checks

- [ ] Insert on a stereo track: Ch1/Ch2 knobs, Gang, L/R vs M/S, Detector Link.
- [ ] Insert on a mono track: Ch2, Gang, topology and Link are dimmed and
      non-interactive; Ch1 reads `CH 1 · MONO`.
- [ ] Enable the external sidechain bus; route a key and confirm GR follows it,
      then mute/disconnect the key and confirm 0 dB GR.
- [ ] Drag a knob (vertical, Shift fine), wheel, Alt/right-click reset, and
      double-click numeric entry (Enter/click-away commits, Escape reverts).
- [ ] Confirm Control Gang moves both channel banks while the host's two
      parameters remain independent and automatable.
- [ ] Sweep automation on Input, Threshold, Bias, Mix, Color and Detector Link;
      no zipper or stepping is audible.
- [ ] Toggle True Bypass; telemetry and both rows dim and audio passes cleanly.
- [ ] Toggle Delta; only the removed dynamics/coloration is audible.
- [ ] Mix 0% and True Bypass null against the host's latency compensation.
- [ ] Open the Drawer: Calibration + Lock, Balance, Unit Seed + RND/IDEAL +
      Lock, Live/Render OS, Phase, and the latency chip.
- [ ] Load each factory preset; Calibration and Unit Seed stay at their locked
      values. Unlock them and confirm the preset values apply.
- [ ] A/B: copy A to B, edit, switch A/B, undo/redo. Confirm the change is
      click-free and the buttons reflect the active slot.
- [ ] Level-Match on 3+ seconds of programme material: the button measures for
      ~3 s, writes Output, and the BYPASS/A-B comparison is loudness-matched
      within 0.5 LU.
- [ ] PreSonus Studio One (if available): the mixer GR meter follows Mesh's
      live maximum channel GR.
- [ ] Multi-instance: 8+ instances on a busy session; no CPU spikes, no GUI
      glitches, and editor open/close during playback is clean.
- [ ] Save, close, reopen the project; all parameters, locks, A/B slots and
      factory-preset selection restore.

## Sign-off

- [ ] Standalone and at least one DAW checked on the studio machine.
- [ ] Any visual overlap/clipping at 75%, 100%, 125%, 150% and 200% recorded
      with a screenshot and fixed before release.
