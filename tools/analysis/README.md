# Mesh analysis rig

Renders signals through the headless `mesh_render` CLI and measures the v1
acceptance metrics: static GR curve, step attack/release, frequency response,
THD spectrum, aliasing floor, parallel magnitude ripple, Delta null, and
optional drop-in WAV comparisons.

Managed with `uv`. From the repo root:

```bash
uv run --project tools/analysis --locked python tools/analysis/analyze.py \
    --renderer build/release/tests/mesh_render.exe \
    --outdir build/analysis
```

Results: `report.md`, `report.json`, and one PNG per metric in `--outdir`.

## Reading the report

- `ok` means the metric has an explicit spec threshold and passed it.
- `fail` means it was measurable and missed the threshold.
- `baseline` means the subsystem does not exist yet. The value is still
  measured and shown, but not asserted.

The rig probes the renderer before reporting: it renders with and without each
parameter and checks whether the output actually changes. A passthrough engine
therefore cannot produce an all-green report. The probe results are printed in
the report's "Renderer capabilities" table.

A render that is silent (below -120 dBFS), contains non-finite samples, times
out, or cannot be written aborts the run with a non-zero exit rather than
producing a meaningless verdict.

## Step timing

Attack/release is measured on a 10 kHz carrier with a sample-accurate Hilbert
envelope. A 1 kHz carrier cannot resolve the 0.1-0.9 ms attack targets because
its own envelope period is 1 ms. RC1 (0.2 ms / 0.3 s) is the engine default and
is asserted once gain reduction exists; the other time constants need the
timing network from ticket 03 and a `--time` sweep.

## Tests

```bash
uv run --project tools/analysis --locked --group dev pytest -q tools/analysis/tests
```
