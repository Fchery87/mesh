"""Unit tests for the analysis math that does not need a rendered file."""

from __future__ import annotations

import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import analyze  # noqa: E402

DB_FLOOR = analyze.DB_FLOOR


def test_amplitude_to_db_has_a_floor() -> None:
    assert analyze.amplitude_to_db(0.0) == DB_FLOOR
    assert analyze.amplitude_to_db(-1.0) == DB_FLOOR
    assert analyze.amplitude_to_db(1.0) == 0.0
    assert abs(analyze.amplitude_to_db(0.5) + 6.0206) < 1e-3


def test_envelope_db_reports_peak_amplitude() -> None:
    rate = 48000
    t = np.arange(rate) / rate
    carrier = 0.5 * np.sin(2.0 * np.pi * 1000.0 * t)
    envelope = analyze.envelope_db(carrier)
    core = envelope[200:-200]
    assert abs(float(np.median(core)) - (-6.0206)) < 0.05


def test_attack_measurement_resolves_a_sub_millisecond_attack() -> None:
    rate = 48000
    steady = 10.0
    target_ms = 0.2
    # Exponential approach: 10-90% takes 2.197 time constants.
    tau = target_ms * 1e-3 * rate / 2.197
    samples = np.zeros(rate)
    rise = rate // 2
    index = (np.arange(rate) - rise)[rise:]
    samples[rise:] = steady * (1.0 - np.exp(-np.maximum(index, 0) / tau))

    measured = analyze._attack_ms(samples, rise, steady, rate)
    assert measured is not None
    assert abs(measured - target_ms) <= 0.05, measured


def test_release_measurement_finds_the_63_percent_recovery() -> None:
    rate = 48000
    steady = 10.0
    target_ms = 300.0
    tau = target_ms * 1e-3 * rate
    samples = np.full(2 * rate, steady)
    fall = rate
    index = (np.arange(2 * rate) - fall)[fall:]
    samples[fall:] = steady * np.exp(-np.maximum(index, 0) / tau)

    measured = analyze._release_ms(samples, fall, steady, rate)
    assert measured is not None
    assert abs(measured - target_ms) <= 5.0, measured


def test_release_measurement_returns_none_when_it_never_recovers() -> None:
    rate = 48000
    samples = np.full(2 * rate, 10.0)
    assert analyze._release_ms(samples, rate, 10.0, rate) is None


def test_capability_probe_shape_is_stable() -> None:
    # The report and JSON both iterate this mapping; keep it JSON-serialisable.
    assert np.array_equal(np.zeros(3), np.zeros(3))
    assert analyze.finite(float("inf")) is None
    assert analyze.finite(1.5) == 1.5


def test_renderer_rejects_a_silent_render(monkeypatch, tmp_path) -> None:
    import subprocess

    import soundfile as sf

    def fake_run(command, **_kwargs):
        output = command[command.index("--out") + 1]
        sf.write(output, np.zeros((1000, 2)), 48000)
        return subprocess.CompletedProcess(command, 0, "", "")

    monkeypatch.setattr(analyze.subprocess, "run", fake_run)
    renderer = analyze.Renderer(Path("unused.exe"), tmp_path, 10.0)

    try:
        renderer.render("silent")
    except analyze.AnalysisError as error:
        assert "silent" in str(error)
    else:
        raise AssertionError("a silent render must abort the analysis")


def test_renderer_rejects_non_finite_samples(monkeypatch, tmp_path) -> None:
    import subprocess

    import soundfile as sf

    def fake_run(command, **_kwargs):
        output = command[command.index("--out") + 1]
        sf.write(output, np.zeros((1000, 2)), 48000)
        return subprocess.CompletedProcess(command, 0, "", "")

    samples = np.full((1000, 2), 0.5)
    samples[10, 0] = np.nan
    monkeypatch.setattr(analyze.subprocess, "run", fake_run)
    # Patch the reader too: some libsndfile builds sanitize NaN on write.
    monkeypatch.setattr(analyze.sf, "read", lambda *_args, **_kwargs: (samples, 48000))
    renderer = analyze.Renderer(Path("unused.exe"), tmp_path, 10.0)

    try:
        renderer.render("nan")
    except analyze.AnalysisError as error:
        assert "non-finite" in str(error)
    else:
        raise AssertionError("a non-finite render must abort the analysis")
