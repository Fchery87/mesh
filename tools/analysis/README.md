# Mesh analysis rig

Renders signals through the headless `mesh_render` CLI and measures the eight
v1 acceptance metrics: static GR curve, step attack/release, frequency response,
THD spectrum, aliasing floor, parallel magnitude ripple, Delta null, and
optional drop-in WAV comparisons.

Managed with `uv`. From the repo root:

```bash
uv run --project tools/analysis --locked tools/analysis/analyze.py \
    --renderer build/release/tests/mesh_render.exe \
    --outdir build/analysis
```

Results: `report.md`, `report.json`, and one PNG per metric in `--outdir`.

Ticket 01 ships a passthrough `MeshEngine`, so metrics that depend on gain
reduction are reported with `baseline` status and the measured value, not a
pass/fail verdict. They become meaningful once the gain cell lands in tickets
02 and 03.
