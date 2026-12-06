"""End-to-end validation of the step metric against a known gain trajectory.

Requires a built mesh_render binary in MESH_RENDERER (set by CTest). The
reference cell (--test-cell rc1) applies the RC1 target: 10 dB steady
reduction, 10-90% attack in 0.2 ms, 63.2% release recovery in 0.3 s. If the
measurement cannot recover those numbers, the step metric is wrong.
"""

from __future__ import annotations

import os
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import analyze  # noqa: E402

RENDERER = os.environ.get("MESH_RENDERER")


@pytest.mark.skipif(not RENDERER, reason="MESH_RENDERER is not set")
def test_reference_cell_recovers_rc1_targets(tmp_path) -> None:
    renderer = analyze.Renderer(Path(RENDERER), tmp_path, 120.0)
    metric = analyze.measure_step_timing(
        renderer, tmp_path, 48000, has_gain_reduction=True, test_cell="rc1"
    )

    assert metric.status == "ok", metric.detail
    attack = metric.extra["attack_ms"]
    release = metric.extra["release_ms"]
    assert attack is not None, metric.detail
    assert release is not None, metric.detail
    assert abs(attack - 0.2) <= 0.05, f"attack {attack} ms"
    assert abs(release - 300.0) <= 30.0, f"release {release} ms"
    assert abs(metric.extra["steady_gr_db"] - 10.0) <= 0.5


@pytest.mark.skipif(not RENDERER, reason="MESH_RENDERER is not set")
def test_passthrough_step_is_honestly_baseline(tmp_path) -> None:
    renderer = analyze.Renderer(Path(RENDERER), tmp_path, 120.0)
    metric = analyze.measure_step_timing(renderer, tmp_path, 48000, has_gain_reduction=False)

    assert metric.status == "baseline"
    assert metric.value is not None and abs(metric.value) < 0.05
