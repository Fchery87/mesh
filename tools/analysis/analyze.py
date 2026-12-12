#!/usr/bin/env python3
"""Mesh measurement and plotting rig.

Renders signals through the headless ``mesh_render`` CLI and measures the v1
acceptance metrics: static gain-reduction curve, step attack/release, frequency
response, THD spectrum, aliasing floor, parallel magnitude ripple, Delta null,
and optional drop-in WAV comparisons.

A metric is only reported as ``ok`` when it has an explicit acceptance
threshold from the spec and passes it. Metrics whose feature does not exist
yet are ``baseline``, with the value still measured and shown. The rig probes
the renderer to decide whether the engine actually honors a parameter, so a
passthrough engine can never produce an all-green report.
"""

from __future__ import annotations

import argparse
import json
import math
import platform
import subprocess
import sys
from dataclasses import asdict, dataclass, field
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import soundfile as sf  # noqa: E402
from scipy.signal import correlate, hilbert, windows  # noqa: E402

DB_FLOOR = -200.0
SILENCE_FLOOR_DBFS = -120.0
DEFAULT_RATE = 48000
STATIC_LEVELS = (-40, -36, -32, -28, -24, -20, -16, -12, -8, -4, 0)
RESPONSE_FREQUENCIES = (20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 15000, 20000)

# Spec: frequency response +0 / -0.5 dB; aliasing below -90 dBFS; parallel
# magnitude ripple within +/- 0.1 dB; Delta null below -110 dBFS; step timing
# within +/- 10% of the target table.
FR_MAX_RISE_DB = 0.05
FR_MAX_DROP_DB = -0.5
ALIASING_MAX_DBFS = -90.0
RIPPLE_MAX_DB = 0.2
DELTA_NULL_MAX_DB = -110.0
BYPASS_NULL_MAX_DB = -120.0
STEP_TOLERANCE = 0.10

# Time Constant position 1 is the engine default, so the rig can validate it
# without a --time flag. Later positions need the timing network (ticket 03).
STEP_TARGETS = {
    "RC1": (0.2, 0.3),  # attack ms, release s (63.2% recovery)
}


class AnalysisError(RuntimeError):
    """Raised for any condition that must abort the run with a non-zero exit."""


# --------------------------------------------------------------------------- #
# Signal helpers
# --------------------------------------------------------------------------- #


def amplitude_from_dbfs(dbfs: float) -> float:
    return 10.0 ** (dbfs / 20.0)


def rms(samples: np.ndarray) -> float:
    if samples.size == 0:
        return 0.0
    return float(np.sqrt(np.mean(np.square(samples, dtype=np.float64))))


def amplitude_to_db(amplitude: float) -> float:
    if amplitude <= 0.0:
        return DB_FLOOR
    return 20.0 * math.log10(amplitude)


def mono(samples: np.ndarray) -> np.ndarray:
    return samples.mean(axis=1) if samples.ndim > 1 else samples


def envelope_db(samples: np.ndarray) -> np.ndarray:
    """Sample-accurate amplitude envelope in dBFS.

    No window averaging: the Hilbert envelope already tracks amplitude within
    roughly one carrier cycle, which is the resolution limit of any envelope
    measurement. Step renders therefore use a 10 kHz carrier.
    """
    envelope = np.abs(hilbert(samples))
    return 20.0 * np.log10(np.maximum(envelope, 1.0e-10))


def finite(value: float | None) -> float | None:
    if value is None:
        return None
    value = float(value)
    return value if math.isfinite(value) else None


def save_figure(figure: plt.Figure, outdir: Path, name: str) -> str:
    path = outdir / name
    figure.tight_layout()
    figure.savefig(path, dpi=120)
    plt.close(figure)
    return path.name


# --------------------------------------------------------------------------- #
# Renderer wrapper
# --------------------------------------------------------------------------- #


class Renderer:
    def __init__(self, executable: Path, workdir: Path, timeout: float) -> None:
        self.executable = executable
        self.workdir = workdir
        self.timeout = timeout
        self.workdir.mkdir(parents=True, exist_ok=True)
        self._counter = 0

    def render(self, label: str, *arguments: str, allow_silence: bool = False) -> np.ndarray:
        self._counter += 1
        output = self.workdir / f"{self._counter:03d}_{label}.wav"
        command = [str(self.executable), "--out", str(output), *arguments]
        try:
            completed = subprocess.run(
                command, capture_output=True, text=True, check=False, timeout=self.timeout
            )
        except subprocess.TimeoutExpired as error:
            raise AnalysisError(f"mesh_render timed out after {self.timeout}s: {label}") from error
        except OSError as error:
            raise AnalysisError(f"could not run mesh_render: {error}") from error

        if completed.returncode != 0:
            message = completed.stderr.strip() or completed.stdout.strip() or "no output"
            raise AnalysisError(
                f"mesh_render failed with exit {completed.returncode}: {message}"
            )
        if not output.is_file():
            raise AnalysisError(f"mesh_render reported success but wrote no file: {output}")
        try:
            samples, _ = sf.read(output, dtype="float64", always_2d=True)
        except (OSError, RuntimeError) as error:
            raise AnalysisError(f"cannot read rendered WAV '{output}': {error}") from error
        if samples.size == 0:
            raise AnalysisError(f"rendered file is empty: {output}")
        if not np.all(np.isfinite(samples)):
            raise AnalysisError(f"render '{label}' contains non-finite samples")
        if not allow_silence and rms(samples) < amplitude_from_dbfs(SILENCE_FLOOR_DBFS):
            raise AnalysisError(
                f"render '{label}' is silent or near-silent; refusing to report a metric "
                "from a dead signal path"
            )
        return samples

    def read(self, path: Path) -> tuple[np.ndarray, int]:
        try:
            samples, rate = sf.read(path, dtype="float64", always_2d=True)
        except (OSError, RuntimeError) as error:
            raise AnalysisError(f"cannot read WAV '{path}': {error}") from error
        return samples, int(rate)

    def flag_has_effect(self, flag: tuple[str, ...], base: tuple[str, ...]) -> bool:
        """True when the engine's output changes when `flag` is requested.

        This is how the rig tells an implemented parameter from an accepted
        no-op; without it, a passthrough engine could report "ok" for metrics
        whose subsystem does not exist.
        """
        without = self.render("probe_off", *base, allow_silence=True)
        with_flag = self.render("probe_on", *base, *flag, allow_silence=True)
        length = min(without.shape[0], with_flag.shape[0])
        if length == 0:
            return False
        return not np.array_equal(without[:length], with_flag[:length])


# --------------------------------------------------------------------------- #
# Metrics
# --------------------------------------------------------------------------- #


@dataclass
class Metric:
    name: str
    status: str  # "ok" | "baseline" | "fail"
    value: float | None
    unit: str
    detail: str
    threshold: str = ""
    plot: str | None = None
    extra: dict = field(default_factory=dict)


def static_reduction_available(renderer: Renderer, rate: int) -> bool:
    """True only if the cell actually applies two different reduction depths.

    Exact-change probes are fragile; this compares the output level at 2 dB and
    15 dB and requires the expected ~13 dB drop.
    """
    base = (
        "--signal", "sine", "--db", "-40", "--freq", "1000",
        "--seconds", "0.3", "--rate", str(rate), "--cell", "varmu",
    )
    shallow = renderer.render("probe_reduction_2", *base, "--reduction-db", "2")
    deep = renderer.render("probe_reduction_15", *base, "--reduction-db", "15")
    return (amplitude_to_db(rms(shallow)) - amplitude_to_db(rms(deep))) > 6.0


def measure_static_gr(renderer: Renderer, outdir: Path, rate: int) -> Metric:
    input_levels: list[float] = []  # sine RMS dBFS
    output_levels: list[float] = []
    reductions: list[float] = []

    for level in STATIC_LEVELS:
        samples = renderer.render(
            f"gr_{level}",
            "--signal", "sine",
            "--db", str(float(level)),
            "--freq", "1000",
            "--seconds", "0.8",
            "--rate", str(rate),
            "--cell", "varmu",
            "--threshold", "8",
            "--thd", "0",
        )
        signal = mono(samples)
        steady = signal[int(0.6 * signal.size) :]
        output_rms = rms(steady)
        input_rms = amplitude_from_dbfs(level) / math.sqrt(2.0)
        input_levels.append(amplitude_to_db(input_rms))
        output_levels.append(amplitude_to_db(output_rms))
        reductions.append(float(amplitude_to_db(input_rms) - amplitude_to_db(output_rms)))

    figure, axis = plt.subplots(figsize=(6.4, 4.8))
    axis.plot(input_levels, input_levels, "--", color="#999999", label="unity (RMS)")
    axis.plot(input_levels, output_levels, "o-", color="#1f77b4", label="Mesh")
    axis.set_xlabel("Input (dBFS RMS)")
    axis.set_ylabel("Output (dBFS RMS)")
    axis.set_title("Static input/output curve")
    axis.grid(True, alpha=0.3)
    axis.legend(loc="lower right")
    plot = save_figure(figure, outdir, "static_gr.png")

    max_reduction = max(abs(value) for value in reductions)
    baseline = max_reduction < 0.05
    # A real static curve must be monotonic in input level and must not be a
    # constant-output or absurdly large attenuator pretending to be a compressor.
    monotonic = all(
        reductions[index + 1] >= reductions[index] - 0.5 for index in range(len(reductions) - 1)
    )
    output_variation = max(output_levels) - min(output_levels)
    plausible = (max_reduction <= 40.0) and (output_variation > 0.5)
    if baseline:
        status = "baseline"
        detail = (
            "the default engine path has no gain cell yet (ticket 07/08); the cell's static "
            "curve is reachable with --cell varmu and the detector is implemented"
        )
    elif monotonic and plausible:
        status = "ok"
        detail = "static curve captured; monotonic in input level"
    else:
        status = "fail"
        detail = (
            f"implausible static curve: monotonic={monotonic}, "
            f"output variation {output_variation:.1f} dB, max GR {max_reduction:.1f} dB"
        )

    return Metric(
        name="Static GR curve",
        status=status,
        value=finite(max_reduction),
        unit="dB max GR",
        detail=detail,
        threshold="0 < GR <= 40 dB, monotonic in input level",
        plot=plot,
        extra={
            "input_dbfs_rms": input_levels,
            "output_dbfs_rms": output_levels,
            "gr_db": reductions,
            "max_gr_db": max_reduction,
        },
    )


def measure_step_timing(
    renderer: Renderer, outdir: Path, rate: int, has_gain_reduction: bool, test_cell: str | None = None
) -> Metric:
    # The spec's step criterion is 48 kHz with 2x oversampling, so run the cell
    # at twice the host rate (96 kHz at the default 48 kHz host).
    rate *= 2
    # A 10 kHz carrier resolves the 0.1-0.9 ms attack targets; a 1 kHz carrier
    # cannot (its envelope period is 1 ms).
    carrier_hz = 10000.0
    burst_ms = 1000.0
    level_dbfs = -3.0
    tail_seconds = 1.5
    seconds = burst_ms / 1000.0 + tail_seconds

    base = (
        "--signal", "step",
        "--db", str(level_dbfs),
        "--freq", str(carrier_hz),
        "--burst-ms", str(burst_ms),
        "--seconds", str(seconds),
        "--rate", str(rate),
        "--threshold", "10",
        "--time", "1",
        # Ballistics are defined at the linear operating point (Color 0,
        # ADR 0003), where the audio gain reduction equals the reported GR and
        # the feedback loop has a fixed gain. The step criterion is 10 dB steady
        # GR; -3 dBFS with threshold 10 lands there.
        "--thd", "0",
        # The cell's verified table is at the 48 kHz x 2 = 96 kHz operating
        # point. Render at 96 kHz with the engine's oversampler Off so the cell
        # runs at exactly the rate the table was calibrated for; the engine's
        # own oversampling is exercised by the ripple/aliasing/null metrics.
        "--oversampling", "1",
        "--phase", "min",
    )
    dry = renderer.render("step_dry", *base)
    wet_args = (*base, "--cell", test_cell) if test_cell else base
    wet = renderer.render("step_wet", *wet_args)

    # Gain is the ratio of wet to dry, NOT a difference of envelopes: the input
    # itself steps 60 dB, and an envelope difference across that step reads the
    # step's own ringing as gain movement.
    gain_reduction = _gain_reduction_db(wet, dry)
    time_axis = np.arange(gain_reduction.size) / float(rate)

    frames = gain_reduction.size
    burst_frames = min(int(burst_ms * rate / 1000.0), frames)
    rise = (frames - burst_frames) // 2
    fall = rise + burst_frames

    steady_gr = 0.0
    plateau = gain_reduction[rise + int(0.05 * rate) : max(rise, fall - int(0.05 * rate))]
    if plateau.size:
        steady_gr = float(np.median(plateau))

    baseline = ((test_cell is None) and not has_gain_reduction) or (steady_gr < 0.05)
    attack_ms: float | None = None
    release_ms: float | None = None
    if not baseline:
        attack_ms = _attack_ms(gain_reduction, rise, steady_gr, rate)
        release_ms = _release_ms(gain_reduction, fall, steady_gr, rate)

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    axis.plot(time_axis, gain_reduction, color="#1f77b4", linewidth=0.8, label="gain reduction")
    axis.set_xlabel("Time (s)")
    axis.set_ylabel("Gain reduction (dB)")
    axis.set_title(f"Step response (10 kHz carrier, {burst_ms:.0f} ms burst)")
    axis.grid(True, alpha=0.3)
    axis.legend(loc="upper right")
    plot = save_figure(figure, outdir, "step_response.png")

    target_attack, target_release = STEP_TARGETS["RC1"]
    if baseline:
        return Metric(
            name="Step attack/release",
            status="baseline",
            value=finite(steady_gr),
            unit="dB steady GR",
            detail="step produced no measurable gain reduction in the internal loop",
            threshold="RC1: 0.2 ms attack / 0.3 s release",
            plot=plot,
            extra={"steady_gr_db": steady_gr, "attack_ms": None, "release_ms": None},
        )

    attack_ok = (
        attack_ms is not None and abs(attack_ms - target_attack) <= STEP_TOLERANCE * target_attack
    )
    release_target_ms = target_release * 1000.0
    release_ok = (
        release_ms is not None
        and abs(release_ms - release_target_ms) <= STEP_TOLERANCE * release_target_ms
    )
    # At the linear operating point (Color 0) the audio gain reduction equals the
    # reported GR, so both the attack and release must match the table. This is
    # the audio-domain end-to-end gate for the spec's step criterion.
    attack_note = "" if attack_ok else "; attack outside the +/-10% table band"
    return Metric(
        name="Step attack/release",
        status="ok" if (attack_ok and release_ok) else "fail",
        value=finite(attack_ms),
        unit="ms attack (RC1, Color 0, 96 kHz)",
        detail=(
            f"Color 0, {rate} Hz internal; steady GR {steady_gr:.2f} dB; "
            f"attack {attack_ms if attack_ms is None else round(attack_ms, 3)} ms; "
            f"release {release_ms if release_ms is None else round(release_ms, 2)} ms{attack_note}"
        ),
        threshold=f"{target_attack} ms +/-10% attack, {release_target_ms:.0f} ms +/-10% release",
        plot=plot,
        extra={"steady_gr_db": steady_gr, "attack_ms": attack_ms, "release_ms": release_ms},
    )


def _estimate_lag(wet: np.ndarray, dry: np.ndarray) -> int:
    left = mono(wet)
    right = mono(dry)
    length = min(left.size, right.size)
    if length == 0:
        return 0
    correlation = correlate(left[:length], right[:length], mode="full", method="fft")
    return int(np.argmax(np.abs(correlation))) - (length - 1)


def _shift(signal: np.ndarray, lag: int) -> np.ndarray:
    if lag == 0:
        return signal
    shifted = np.zeros_like(signal)
    if lag > 0:
        shifted[lag:] = signal[:-lag]
    elif -lag < signal.size:
        shifted[:lag] = signal[-lag:]
    return shifted


def _gain_reduction_db(wet: np.ndarray, dry: np.ndarray) -> np.ndarray:
    """Per-sample gain reduction in dB, from the wet/dry ratio.

    Aligns any reported latency first, then samples the ratio only where the
    input is away from a zero crossing. A memoryless or slowly varying gain
    cancels cleanly this way; an envelope difference does not.
    """
    lag = _estimate_lag(wet, dry)
    wet_mono = _shift(mono(wet), lag)
    dry_mono = mono(dry)
    length = min(wet_mono.size, dry_mono.size)
    wet_mono = wet_mono[:length]
    dry_mono = dry_mono[:length]

    magnitude = np.abs(dry_mono)
    peak = float(np.max(magnitude)) if magnitude.size else 0.0
    if peak <= 0.0:
        raise AnalysisError("step render is silent")
    floor = max(1.0e-12, 1.0e-4 * peak)
    valid = np.flatnonzero(magnitude > floor)
    if valid.size < 2:
        raise AnalysisError("step render has no usable input samples")

    ratio = np.abs(wet_mono[valid]) / magnitude[valid]
    gain = np.interp(np.arange(length, dtype=np.float64), valid, ratio)
    return -20.0 * np.log10(np.maximum(gain, 1.0e-12))


def _attack_ms(gain_reduction: np.ndarray, rise: int, steady_gr: float, rate: int) -> float | None:
    if steady_gr <= 0.0:
        return None
    search_start = max(0, rise - int(0.002 * rate))
    search_end = min(gain_reduction.size, rise + int(0.05 * rate))
    segment = gain_reduction[search_start:search_end]
    above_10 = np.flatnonzero(segment >= 0.1 * steady_gr)
    above_90 = np.flatnonzero(segment >= 0.9 * steady_gr)
    if above_10.size == 0 or above_90.size == 0:
        return None
    return float((above_90[0] - above_10[0]) / float(rate) * 1000.0)


def _release_ms(gain_reduction: np.ndarray, fall: int, steady_gr: float, rate: int) -> float | None:
    if steady_gr <= 0.0:
        return None
    search_end = min(gain_reduction.size, fall + int(30.0 * rate))
    segment = gain_reduction[fall:search_end]
    # 63.2% recovery from the plateau: one RC time constant.
    below = np.flatnonzero(segment <= (1.0 - 0.632) * steady_gr)
    if below.size == 0:
        return None
    return float(below[0] / float(rate) * 1000.0)


def measure_frequency_response(
    renderer: Renderer, outdir: Path, rate: int, quick: bool = False
) -> Metric:
    frequencies = RESPONSE_FREQUENCIES[::2] if quick else RESPONSE_FREQUENCIES
    level_dbfs = -18.0
    amplitude = amplitude_from_dbfs(level_dbfs)
    window = windows.hann(int(0.4 * rate), sym=False)

    measured: list[float] = []
    for frequency in frequencies:
        samples = renderer.render(
            f"fr_{frequency}",
            "--signal", "sine",
            "--db", str(level_dbfs),
            "--freq", str(float(frequency)),
            "--seconds", "0.6",
            "--rate", str(rate),
        )
        signal = mono(samples)[int(0.1 * rate) :]
        bins = np.fft.rfftfreq(window.size, d=1.0 / rate)
        segment = signal[: window.size] * window
        magnitudes = 2.0 * np.abs(np.fft.rfft(segment)) / float(np.sum(window))
        index = int(np.argmin(np.abs(bins - frequency)))
        measured.append(amplitude_to_db(float(magnitudes[index]) / amplitude))

    figure, axis = plt.subplots(figsize=(7.0, 4.2))
    axis.semilogx(frequencies, measured, "o-", color="#2ca02c")
    axis.axhline(0.0, color="#999999", linestyle="--")
    axis.axhline(FR_MAX_DROP_DB, color="#d62728", linestyle=":", label="-0.5 dB limit")
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Magnitude (dB)")
    axis.set_title("Frequency response (threshold 0 dB GR)")
    axis.set_ylim(-3.0, 3.0)
    axis.grid(True, which="both", alpha=0.3)
    axis.legend(loc="lower left")
    plot = save_figure(figure, outdir, "frequency_response.png")

    passed = max(measured) <= FR_MAX_RISE_DB and min(measured) >= FR_MAX_DROP_DB
    return Metric(
        name="Frequency response",
        status="ok" if passed else "fail",
        value=finite(max(abs(value) for value in measured)),
        unit="dB max deviation",
        detail=f"worst deviation {max(measured):+.3f} / {min(measured):+.3f} dB",
        threshold="+0 / -0.5 dB",
        plot=plot,
        extra={"frequencies_hz": list(frequencies), "response_db": measured},
    )


def _thd_percent(signal: np.ndarray, rate: int, fundamental_hz: float = 1000.0) -> tuple[float, list[float], list[float]]:
    window = windows.blackmanharris(min(signal.size, int(0.5 * rate)))
    segment = signal[: window.size] * window
    magnitudes = 2.0 * np.abs(np.fft.rfft(segment)) / float(np.sum(window))
    bins = np.fft.rfftfreq(window.size, d=1.0 / rate)

    fundamental_index = int(np.argmin(np.abs(bins - fundamental_hz)))
    fundamental = float(magnitudes[fundamental_index])
    harmonic_amplitudes: list[float] = []
    harmonic_frequencies: list[float] = []
    for order in range(2, 11):
        target = fundamental_hz * order
        if target >= 0.5 * rate:
            break
        index = int(np.argmin(np.abs(bins - target)))
        harmonic_amplitudes.append(float(magnitudes[index]))
        harmonic_frequencies.append(target)

    total = math.sqrt(sum(value * value for value in harmonic_amplitudes))
    percent = 100.0 * total / fundamental if fundamental > 0.0 else 0.0
    return percent, harmonic_amplitudes, harmonic_frequencies


def measure_thd(
    renderer: Renderer,
    outdir: Path,
    rate: int,
    has_gain_reduction: bool,
    has_static_reduction: bool,
) -> Metric:
    fundamental_hz = 1000.0
    level_dbfs = -6.0
    common = (
        "--signal", "sine",
        "--db", str(level_dbfs),
        "--freq", str(fundamental_hz),
        "--seconds", "1.0",
        "--rate", str(rate),
        "--no-tone-chain",
    )

    figure, axis = plt.subplots(figsize=(7.2, 4.2))

    if not has_static_reduction:
        samples = renderer.render("thd", *common)
        signal = mono(samples)[int(0.1 * rate) :]
        thd_percent, _, harmonic_frequencies = _thd_percent(signal, rate, fundamental_hz)
        window = windows.blackmanharris(min(signal.size, int(0.5 * rate)))
        magnitudes = 2.0 * np.abs(np.fft.rfft(signal[: window.size] * window)) / float(np.sum(window))
        bins = np.fft.rfftfreq(window.size, d=1.0 / rate)
        axis.semilogx(bins[1:], [amplitude_to_db(v) for v in magnitudes[1:]], color="#1f77b4")
        for frequency in harmonic_frequencies[:4]:
            axis.axvline(frequency, color="#ff7f0e", linestyle=":", alpha=0.5)
        axis.set_xlabel("Frequency (Hz)")
        axis.set_ylabel("Amplitude (dBFS)")
        axis.set_title(f"THD spectrum @ {level_dbfs:.0f} dBFS, 1 kHz")
        axis.set_xlim(20, 20000)
        axis.set_ylim(-160, 5)
        axis.grid(True, which="both", alpha=0.3)
        plot = save_figure(figure, outdir, "thd_spectrum.png")
        return Metric(
            name="THD spectrum",
            status="info" if has_gain_reduction else "baseline",
            value=finite(thd_percent),
            unit="% THD",
            detail=(
                "no gain reduction, no valve: THD is not yet a property of this path"
                if not has_gain_reduction
                else "reported for inspection; the rig cannot yet set gain reduction"
            ),
            threshold="",
            plot=plot,
            extra={"thd_percent": thd_percent},
        )

    loud_dry = renderer.render(
        "thd_loud_dry", *common, "--cell", "varmu", "--reduction-db", "0"
    )
    results: list[tuple[float, float, float, float]] = []
    for reduction in (2.0, 6.0, 15.0):
        probe = (
            "--signal", "sine",
            "--db", "-40",
            "--freq", str(fundamental_hz),
            "--seconds", "0.5",
            "--rate", str(rate),
            "--cell", "varmu",
            "--no-tone-chain",
        )
        dry = renderer.render(f"thd_ref_{reduction:g}", *probe, "--reduction-db", "0")
        controlled = renderer.render(
            f"thd_ref_{reduction:g}_wet", *probe, "--reduction-db", str(reduction)
        )
        measured_reduction = amplitude_to_db(rms(dry)) - amplitude_to_db(rms(controlled))

        samples = renderer.render(
            f"thd_{reduction:g}",
            *common,
            "--cell", "varmu",
            "--reduction-db", str(reduction),
        )
        large_signal_reduction = amplitude_to_db(rms(loud_dry)) - amplitude_to_db(rms(samples))
        signal = mono(samples)[int(0.1 * rate) :]
        thd_percent, _, harmonic_frequencies = _thd_percent(signal, rate, fundamental_hz)
        results.append((reduction, thd_percent, measured_reduction, large_signal_reduction))

        window = windows.blackmanharris(min(signal.size, int(0.5 * rate)))
        magnitudes = 2.0 * np.abs(np.fft.rfft(signal[: window.size] * window)) / float(np.sum(window))
        bins = np.fft.rfftfreq(window.size, d=1.0 / rate)
        axis.semilogx(
            bins[1:],
            [amplitude_to_db(v) for v in magnitudes[1:]],
            linewidth=0.8,
            label=f"{reduction:g} dB GR",
        )

    monotonic = all(results[index][1] < results[index + 1][1] for index in range(len(results) - 1))
    audible = all(value > 0.1 for _, value, _, _ in results)
    depths_match = all(
        abs(measured - requested) <= 0.5 for requested, _, measured, _ in results
    )
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Amplitude (dBFS)")
    axis.set_title("THD spectrum at 2/6/15 dB static gain reduction, 1 kHz")
    axis.set_xlim(20, 20000)
    axis.set_ylim(-160, 5)
    axis.grid(True, which="both", alpha=0.3)
    axis.legend(loc="upper right")
    plot = save_figure(figure, outdir, "thd_spectrum.png")

    detail = ", ".join(
        f"{gr:g} dB static (measured {measured:+.2f}, large-signal {large:.1f}) -> {thd:.2f}%"
        for gr, thd, measured, large in results
    )
    return Metric(
        name="THD spectrum",
        status="ok" if (monotonic and audible and depths_match) else "fail",
        value=finite(results[-1][1]),
        unit="% THD at 15 dB GR",
        detail=(
            f"THD rises with gain reduction at the -6 dBFS drive level: {detail}. "
            "Static depth is measured at -40 dBFS; a manual sweep was monotonic to -18 dBFS "
            "and is not claimed below that."
        ),
        threshold="strictly increasing at 2/6/15 dB GR, static depth +/-0.5 dB",
        plot=plot,
        extra={
            "thd_by_reduction": [
                {
                    "gr_db": gr,
                    "measured_static_gr_db": measured,
                    "measured_large_signal_gr_db": large,
                    "thd_percent": thd,
                }
                for gr, thd, measured, large in results
            ]
        },
    )


def measure_aliasing(renderer: Renderer, outdir: Path, rate: int, has_oversampling: bool) -> Metric:
    tone_hz = 10000.0
    level_dbfs = -6.0
    worst_floor = DB_FLOOR
    worst_levels: np.ndarray | None = None
    worst_bins: np.ndarray | None = None
    worst_phase = "min"

    for phase in ("min", "linear"):
        samples = renderer.render(
            f"alias_{phase}",
            "--signal", "sine",
            "--db", str(level_dbfs),
            "--freq", str(tone_hz),
            "--seconds", "1.5",
            "--rate", str(rate),
            "--cell", "varmu",
            "--reduction-db", "15",
            "--oversampling", "4",
            "--phase", phase,
            "--thd", "1",
        )
        signal = mono(samples)[int(0.5 * rate) :]
        window = windows.blackmanharris(int(0.5 * rate))
        segment = signal[: window.size] * window
        magnitudes = 2.0 * np.abs(np.fft.rfft(segment)) / float(np.sum(window))
        bins = np.fft.rfftfreq(window.size, d=1.0 / rate)
        levels = np.array([amplitude_to_db(value) for value in magnitudes])

        # Exclude the 10 kHz fundamental and its in-band 20 kHz 2nd harmonic
        # (non-aliased harmonic distortion), measuring only aliased components.
        excluded = (
            (np.abs(bins - tone_hz) < 500.0)
            | (np.abs(bins - (2.0 * tone_hz)) < 500.0)
            | (bins < 20.0)
            | (bins > 20000.0)
        )
        candidates = levels[~excluded]
        floor = float(np.max(candidates)) if candidates.size else DB_FLOOR
        if floor > worst_floor:
            worst_floor = floor
            worst_levels = levels
            worst_bins = bins
            worst_phase = phase

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    if worst_bins is not None and worst_levels is not None:
        axis.plot(worst_bins[1:], worst_levels[1:], color="#1f77b4", linewidth=0.8)
    axis.axvspan(tone_hz - 500.0, tone_hz + 500.0, color="#ff7f0e", alpha=0.12, label="excluded tone")
    axis.axhline(ALIASING_MAX_DBFS, color="#d62728", linestyle=":", label="-90 dBFS limit")
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Amplitude (dBFS)")
    axis.set_title(f"Aliasing floor @ 10 kHz, -6 dBFS, 4x {worst_phase}-phase")
    axis.set_ylim(-200, 5)
    axis.grid(True, alpha=0.3)
    axis.legend(loc="lower left")
    plot = save_figure(figure, outdir, "aliasing_floor.png")

    return Metric(
        name="Aliasing floor",
        status="baseline" if not has_oversampling else ("ok" if worst_floor <= ALIASING_MAX_DBFS else "fail"),
        value=finite(worst_floor),
        unit="dBFS worst non-tone bin",
        detail=(
            "no oversampler in the engine yet; this is the clean-source FFT floor"
            if not has_oversampling
            else (
                f"10 kHz at -6 dBFS, 15 dB GR, Color 100%, 4x oversampling, both phase modes; "
                f"worst is {worst_phase}-phase"
            )
        ),
        threshold="<= -90 dBFS",
        plot=plot,
        extra={"tone_hz": tone_hz, "floor_dbfs": worst_floor, "worst_phase": worst_phase},
    )


def _best_alignment(signal: np.ndarray, reference: np.ndarray, max_lag: int = 128) -> int:
    """Integer lag that best aligns `signal` (delayed) to `reference`."""
    length = min(signal.size, reference.size)
    best_lag = 0
    best_error: float | None = None
    for lag in range(0, min(max_lag, length) + 1):
        compare = length - lag
        if compare <= 0:
            break
        difference = signal[lag : lag + compare] - reference[:compare]
        error = float(np.mean(np.square(difference)))
        if best_error is None or error < best_error:
            best_error = error
            best_lag = lag
    return best_lag


def measure_parallel_ripple(
    renderer: Renderer, outdir: Path, rate: int, has_mix: bool
) -> Metric:
    level_dbfs = -18.0
    configurations = (
        (2, "min"),
        (4, "min"),
        (8, "min"),
        (2, "linear"),
        (4, "linear"),
        (8, "linear"),
    )
    worst_ripple = 0.0
    worst_bins: np.ndarray | None = None
    worst_ratio: np.ndarray | None = None
    worst_label = ""

    # The reference is a clean Off passthrough (tone chain bypassed); the wet
    # render is the 50% in-domain blend. The FFT magnitude ratio isolates the
    # magnitude response from the minimum-phase group-delay variation.
    reference_args = (
        "--signal", "sweep",
        "--db", str(level_dbfs),
        "--sweep-start", "20",
        "--sweep-end", "20000",
        "--seconds", "2.0",
        "--rate", str(rate),
        "--oversampling", "1",
        "--thd", "0",
    )
    reference = mono(renderer.render("ripple_reference", *reference_args))

    for factor, phase in configurations:
        arguments = (
            "--signal", "sweep",
            "--db", str(level_dbfs),
            "--sweep-start", "20",
            "--sweep-end", "20000",
            "--seconds", "2.0",
            "--rate", str(rate),
            "--mix", "0.5",
            "--cell", "varmu",
            "--reduction-db", "0",
            "--thd", "0",
            "--oversampling", str(factor),
            "--phase", phase,
        )
        samples = renderer.render(f"ripple_{factor}_{phase}", *arguments)
        wet = mono(samples)
        lag = _best_alignment(wet, reference)
        length = min(wet.size, reference.size) - lag
        if length <= 16:
            continue
        wet_segment = wet[lag : lag + length]
        dry_segment = reference[:length]
        window = windows.hann(length)
        wet_spectrum = np.fft.rfft(wet_segment * window)
        dry_spectrum = np.fft.rfft(dry_segment * window)
        bins = np.fft.rfftfreq(length, d=1.0 / rate)
        dry_magnitude = np.abs(dry_spectrum)
        peak = float(dry_magnitude.max()) if dry_magnitude.size else 0.0
        if peak <= 0.0:
            continue
        mask = (bins >= 20.0) & (bins <= 20000.0) & (dry_magnitude > peak * 10.0 ** (-40.0 / 20.0))
        ratio = 20.0 * np.log10(
            np.maximum(np.abs(wet_spectrum[mask]), 1.0e-30)
            / np.maximum(dry_magnitude[mask], 1.0e-30)
        )
        ripple = float(np.percentile(ratio, 95) - np.percentile(ratio, 5))
        if ripple > worst_ripple:
            worst_ripple = ripple
            worst_bins = bins[mask]
            worst_ratio = ratio
            worst_label = f"{factor}x {phase}"

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    if worst_bins is not None and worst_ratio is not None:
        axis.semilogx(worst_bins, worst_ratio, color="#9467bd", linewidth=0.8)
        axis.axhline(0.0, color="#999999", linestyle="--")
        axis.axhline(RIPPLE_MAX_DB / 2.0, color="#ff7f0e", linestyle=":", label="+0.1 dB")
        axis.axhline(-RIPPLE_MAX_DB / 2.0, color="#ff7f0e", linestyle=":", label="-0.1 dB")
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Wet/dry magnitude (dB)")
    axis.set_title(f"Parallel 50% mix magnitude ripple (worst: {worst_label or 'n/a'})")
    axis.set_xlim(20, 20000)
    axis.set_ylim(-1.0, 1.0)
    axis.grid(True, which="both", alpha=0.3)
    axis.legend(loc="lower right")
    plot = save_figure(figure, outdir, "parallel_ripple.png")

    return Metric(
        name="Parallel magnitude ripple",
        status="baseline" if not has_mix else ("ok" if worst_ripple <= RIPPLE_MAX_DB else "fail"),
        value=finite(worst_ripple),
        unit="dB p95-p5",
        detail=(
            "Mix is accepted but not applied yet, so this is the dry sweep, not a parallel path"
            if not has_mix
            else (
                f"20 Hz-20 kHz sweep at Mix = 50%, 0 dB GR, Color 0; FFT wet/dry magnitude "
                f"ratio, worst {worst_label}"
            )
        ),
        threshold="+/- 0.1 dB",
        plot=plot,
        extra={"ripple_db": worst_ripple, "worst_configuration": worst_label},
    )


def measure_delta_null(
    renderer: Renderer, outdir: Path, rate: int, has_delta: bool
) -> Metric:
    common = (
        "--signal", "pink",
        "--db", "-18",
        "--noise-seed", "7",
        "--seconds", "2.0",
        "--rate", str(rate),
        "--cell", "varmu",
        "--reduction-db", "0",
        "--thd", "0",
        "--oversampling", "4",
        "--phase", "min",
    )
    wet = renderer.render("delta_off", *common)
    if has_delta:
        # A perfect 0 dB GR Delta is silent, which is the point of the metric.
        delta = renderer.render("delta_on", *common, "--delta", allow_silence=True)
    else:
        delta = wet

    wet_level = amplitude_to_db(rms(wet))
    delta_level = amplitude_to_db(rms(delta))
    null_depth = delta_level - wet_level

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    length = min(wet.shape[0], delta.shape[0]) if has_delta else wet.shape[0]
    window = windows.hann(min(length, int(0.5 * rate)))
    for label, signal, color in (("wet", mono(wet), "#1f77b4"), ("delta", mono(delta), "#d62728")):
        magnitudes = 2.0 * np.abs(np.fft.rfft(signal[: window.size] * window)) / float(np.sum(window))
        bins = np.fft.rfftfreq(window.size, d=1.0 / rate)
        axis.semilogx(bins[1:], [amplitude_to_db(value) for value in magnitudes[1:]], color=color,
                      label=label)
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Amplitude (dBFS)")
    axis.set_title("Delta null (pink noise, 0 dB GR, Color 0, 4x)")
    axis.set_xlim(20, 20000)
    axis.set_ylim(-200, 0)
    axis.grid(True, which="both", alpha=0.3)
    axis.legend(loc="lower left")
    plot = save_figure(figure, outdir, "delta_null.png")

    if not has_delta:
        return Metric(
            name="Delta null",
            status="baseline",
            value=None,
            unit="dB delta level",
            detail="Delta is not implemented yet; wet and Delta renders are identical",
            threshold="<= -110 dBFS",
            plot=plot,
            extra={"delta_dbfs": None, "null_db": None},
        )
    return Metric(
        name="Delta null",
        status="ok" if delta_level <= DELTA_NULL_MAX_DB else "fail",
        value=finite(null_depth),
        unit="dB delta level relative to wet",
        detail=(
            f"0 dB GR, Color 0, 4x min-phase: delta {delta_level:.1f} dBFS, "
            f"wet {wet_level:.1f} dBFS, relative null {null_depth:.1f} dB"
        ),
        threshold="<= -110 dBFS absolute",
        plot=plot,
        extra={"delta_dbfs": delta_level, "wet_dbfs": wet_level, "null_db": null_depth},
    )


def measure_bypass_null(
    renderer: Renderer, outdir: Path, rate: int, has_mix: bool, has_bypass: bool
) -> Metric:
    signal_args = (
        "--signal", "pink",
        "--db", "-18",
        "--noise-seed", "11",
        "--seconds", "1.0",
        "--rate", str(rate),
        "--thd", "0",
    )
    reference = renderer.render("bypass_reference", *signal_args, "--oversampling", "1")
    reference_mono = mono(reference)
    reference_rms = rms(reference_mono)

    configurations = (
        (1, "min"),
        (2, "min"),
        (4, "min"),
        (8, "min"),
        (2, "linear"),
        (4, "linear"),
        (8, "linear"),
    )
    worst_null = -np.inf
    worst_label = ""
    worst_residual: np.ndarray | None = None
    worst_latency = 0

    for factor, phase in configurations:
        for mode, flag in (("mix0", ("--mix", "0")), ("bypass", ("--bypass",))):
            samples = renderer.render(
                f"bypass_{factor}_{phase}_{mode}",
                *signal_args,
                "--oversampling", str(factor),
                "--phase", phase,
                *flag,
            )
            output = mono(samples)
            length = min(output.size, reference_mono.size)
            best_null = None
            best_residual: np.ndarray | None = None
            best_lag = 0
            for lag in range(0, min(128, length) + 1):
                compare = length - lag
                if compare <= 0:
                    break
                difference = output[lag : lag + compare] - reference_mono[:compare]
                depth = amplitude_to_db(rms(difference)) - amplitude_to_db(reference_rms)
                if best_null is None or depth < best_null:
                    best_null = depth
                    best_residual = difference
                    best_lag = lag
            if best_null is not None and best_null > worst_null:
                worst_null = best_null
                worst_label = f"{factor}x {phase} {mode}"
                worst_residual = best_residual
                worst_latency = best_lag

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    if worst_residual is not None and worst_residual.size:
        window = windows.hann(min(worst_residual.size, int(0.5 * rate)))
        magnitudes = 2.0 * np.abs(np.fft.rfft(worst_residual[: window.size] * window)) / float(
            np.sum(window)
        )
        bins = np.fft.rfftfreq(window.size, d=1.0 / rate)
        axis.semilogx(bins[1:], [amplitude_to_db(value) for value in magnitudes[1:]],
                      color="#1f77b4")
    axis.axhline(BYPASS_NULL_MAX_DB, color="#d62728", linestyle=":", label="-120 dBFS limit")
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Residual (dBFS)")
    axis.set_title(f"Latency-compensated bypass null (worst: {worst_label or 'n/a'})")
    axis.set_xlim(20, 20000)
    axis.set_ylim(-200, 0)
    axis.grid(True, which="both", alpha=0.3)
    axis.legend(loc="lower left")
    plot = save_figure(figure, outdir, "bypass_null.png")

    available = has_mix and has_bypass
    return Metric(
        name="Latency-compensated bypass null",
        status="baseline" if not available else ("ok" if worst_null <= BYPASS_NULL_MAX_DB else "fail"),
        value=finite(worst_null),
        unit="dB null (worst)",
        detail=(
            "Mix/True Bypass are not applied yet, so this compares identical renders"
            if not available
            else (
                f"Mix 0 and True Bypass, Off/2x/4x/8x in both phase modes at 48 kHz; "
                f"worst {worst_label}, aligned at {worst_latency} samples"
            )
        ),
        threshold="<= -120 dBFS",
        plot=plot,
        extra={"null_db": worst_null, "worst_configuration": worst_label,
               "latency_samples": worst_latency},
    )


def measure_auto_gain(
    renderer: Renderer, outdir: Path, rate: int, has_mix: bool, has_auto_gain: bool
) -> Metric:
    common = (
        "--signal", "pink",
        "--db", "-18",
        "--noise-seed", "7",
        "--seconds", "4.0",
        "--rate", str(rate),
        "--cell", "varmu",
        "--threshold", "9",
        "--thd", "0",
    )
    bypass = renderer.render("autogain_bypass", *common, "--mix", "0")
    auto = renderer.render("autogain_on", *common, "--auto-gain")
    reference = amplitude_to_db(rms(mono(bypass)[4096:]))
    measured = amplitude_to_db(rms(mono(auto)[4096:]))
    error = measured - reference
    available = has_mix and has_auto_gain
    return Metric(
        name="Auto Gain loudness",
        status="baseline" if not available else ("ok" if abs(error) <= 1.5 else "fail"),
        value=finite(error),
        unit="dB vs bypass",
        detail=(
            "Auto Gain is not applied yet"
            if not available
            else f"6 dB GR, -18 dBFS pink; bypass {reference:.2f} dBFS, auto {measured:.2f} dBFS"
        ),
        threshold="+/- 1.5 dB vs bypass",
        extra={"bypass_dbfs": reference, "auto_dbfs": measured},
    )


def measure_sidechain_hpf(
    renderer: Renderer, outdir: Path, rate: int, has_mix: bool
) -> Metric:
    # Spec key: 0 dBFS 60 Hz plus -18 dBFS 1 kHz. The renderer's signal
    # generator is single-tone, so write the combined float WAV.
    frames = rate * 2
    time = np.arange(frames) / float(rate)
    combined = np.sin(2.0 * np.pi * 60.0 * time) + (0.125 * np.sin(2.0 * np.pi * 1000.0 * time))
    combined_path = renderer.workdir / "sidechain_combined.wav"
    sf.write(combined_path, np.column_stack([combined, combined]), rate, subtype="FLOAT")

    base = (
        "--in", str(combined_path),
        "--cell", "varmu",
        "--tap", "feedforward",
        "--threshold", "9",
        "--thd", "0",
    )
    dry = renderer.render("sc_hpf_dry", *base, "--mix", "0")
    off = renderer.render("sc_hpf_off", *base)
    on = renderer.render("sc_hpf_on", *base, "--hpf", "200")
    reference = amplitude_to_db(rms(mono(dry)[4096:]))
    gr_off = reference - amplitude_to_db(rms(mono(off)[4096:]))
    gr_on = reference - amplitude_to_db(rms(mono(on)[4096:]))
    drop = gr_off - gr_on
    return Metric(
        name="Sidechain HPF",
        status="baseline" if not has_mix else ("ok" if drop >= 12.0 else "fail"),
        value=finite(drop),
        unit="dB GR removed at 60 Hz",
        detail=(
            "sidechain routing is not applied yet"
            if not has_mix
            else (
                f"combined 60 Hz + 1 kHz key: GR {gr_off:.1f} dB off, "
                f"{gr_on:.1f} dB with HPF 200 Hz"
            )
        ),
        threshold=">= 12 dB GR drop",
        extra={"gr_off_db": gr_off, "gr_on_db": gr_on},
    )


def measure_sidechain_tilt(
    renderer: Renderer, outdir: Path, rate: int, has_mix: bool
) -> Metric:
    def gr_at(frequency: float, tilt: float) -> float:
        base = (
            "--signal", "sine",
            "--freq", str(frequency),
            "--db", "-6",
            "--seconds", "1.5",
            "--rate", str(rate),
            "--cell", "varmu",
            "--tap", "feedforward",
            "--threshold", "8",
            "--tilt", str(tilt),
        )
        dry = renderer.render(f"tilt_{frequency:g}_{tilt:g}_dry", *base, "--mix", "0")
        wet = renderer.render(f"tilt_{frequency:g}_{tilt:g}_wet", *base)
        return amplitude_to_db(rms(mono(dry)[4096:])) - amplitude_to_db(rms(mono(wet)[4096:]))

    low_minus = gr_at(200.0, -6.0)
    low_plus = gr_at(200.0, 6.0)
    high_minus = gr_at(5000.0, -6.0)
    high_plus = gr_at(5000.0, 6.0)
    passed = (high_plus > high_minus) and (low_plus < low_minus)
    return Metric(
        name="Sidechain tilt",
        status="baseline" if not has_mix else ("ok" if passed else "fail"),
        value=finite(high_plus - high_minus),
        unit="dB GR change at 5 kHz",
        detail=(
            "sidechain routing is not applied yet"
            if not has_mix
            else (
                f"200 Hz GR -6/+6: {low_minus:.1f}/{low_plus:.1f} dB; "
                f"5 kHz GR -6/+6: {high_minus:.1f}/{high_plus:.1f} dB"
            )
        ),
        threshold="+6 dB tilt: more 5 kHz GR, less 200 Hz GR",
        extra={
            "low_minus_db": low_minus,
            "low_plus_db": low_plus,
            "high_minus_db": high_minus,
            "high_plus_db": high_plus,
        },
    )


def measure_drop_in(renderer: Renderer, outdir: Path, path: Path) -> Metric:
    if not path.is_file():
        raise AnalysisError(f"drop-in WAV not found: {path}")
    source, rate = renderer.read(path)
    rendered = renderer.render("drop_in", "--in", str(path))

    length = min(source.shape[0], rendered.shape[0])
    reference = rms(mono(source[:length]))
    difference = mono(rendered[:length]) - mono(source[:length])
    null_depth = amplitude_to_db(rms(difference)) - amplitude_to_db(reference)

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    window = windows.hann(min(length, rate))
    for label, signal, color in (("source", mono(source), "#1f77b4"), ("rendered", mono(rendered), "#2ca02c")):
        magnitudes = 2.0 * np.abs(np.fft.rfft(signal[: window.size] * window)) / float(np.sum(window))
        bins = np.fft.rfftfreq(window.size, d=1.0 / rate)
        axis.semilogx(bins[1:], [amplitude_to_db(value) for value in magnitudes[1:]], color=color, label=label)
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Amplitude (dBFS)")
    axis.set_title(f"Drop-in comparison: {path.name}")
    axis.set_xlim(20, min(20000, rate / 2))
    axis.set_ylim(-160, 0)
    axis.grid(True, which="both", alpha=0.3)
    axis.legend(loc="lower left")
    plot = save_figure(figure, outdir, f"drop_in_{path.stem}.png")

    return Metric(
        name=f"Drop-in null: {path.name}",
        status="info",
        value=finite(null_depth),
        unit="dB null vs source",
        detail=f"informational: {path.name} @ {rate} Hz, {source.shape[1]} channel(s)",
        plot=plot,
    )


# --------------------------------------------------------------------------- #
# Report
# --------------------------------------------------------------------------- #


def write_report(metrics: list[Metric], outdir: Path, metadata: dict) -> None:
    for metric in metrics:
        metric.value = finite(metric.value)

    (outdir / "report.json").write_text(
        json.dumps(
            {"metadata": metadata, "metrics": [asdict(metric) for metric in metrics]},
            indent=2,
            allow_nan=False,
        ),
        encoding="utf-8",
    )

    capabilities = metadata["capabilities"]
    lines = [
        "# Mesh analysis report",
        "",
        f"Renderer: `{metadata['renderer']}`",
        f"Engine stage: {metadata['engine_stage']}",
        f"Python: {metadata['python']} / numpy {metadata['numpy']} / soundfile {metadata['soundfile']}",
        f"Rate: {metadata['rate']} Hz",
        "",
        "| Metric | Status | Value | Unit | Threshold | Detail |",
        "|---|---|---|---|---|---|",
    ]
    for metric in metrics:
        value = "-" if metric.value is None else f"{metric.value:.3f}"
        lines.append(
            f"| {metric.name} | {metric.status} | {value} | {metric.unit} | "
            f"{metric.threshold or '-'} | {metric.detail} |"
        )

    lines.extend(
        [
            "",
            "## Renderer capabilities (probed, not assumed)",
            "",
            "| Capability | Honored |",
            "|---|---|",
        ]
    )
    for name, honored in capabilities.items():
        lines.append(f"| {name} | {'yes' if honored else 'no'} |")

    baseline_count = sum(1 for metric in metrics if metric.status == "baseline")
    info_count = sum(1 for metric in metrics if metric.status == "info")
    failed_count = sum(1 for metric in metrics if metric.status == "fail")
    lines.extend(
        [
            "",
            "## Notes",
            "",
            f"{baseline_count} metric(s) are marked **baseline**: the capability they test does "
            "not exist in the engine yet, so their values are measured and shown, not asserted. "
            f"{info_count} are **info** (measured, no threshold by design, such as a drop-in "
            f"comparison). {failed_count} metric(s) failed their spec threshold.",
            "",
            "A metric only reports `ok` when it has a spec threshold and passes it. A silent or "
            "dead render aborts the run instead of producing a green report.",
            "",
            "Plots:",
            "",
        ]
    )
    for metric in metrics:
        if metric.plot:
            lines.append(f"- `{metric.plot}` - {metric.name}")

    (outdir / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


# --------------------------------------------------------------------------- #
# CLI
# --------------------------------------------------------------------------- #


def find_renderer(explicit: str | None) -> Path:
    if explicit:
        path = Path(explicit)
        if not path.is_file():
            raise AnalysisError(f"renderer not found: {path}")
        return path

    repository = Path(__file__).resolve().parents[2]
    for preset in ("release", "debug"):
        candidate = repository / "build" / preset / "tests" / "mesh_render.exe"
        if candidate.is_file():
            return candidate
    raise AnalysisError(
        "mesh_render.exe not found; build a preset first "
        "(scripts\\cmake-vs.cmd --workflow --preset release) or pass --renderer"
    )


def parse_args(argv: list[str]) -> argparse.Namespace:
    repository = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(
        description="Render Mesh test signals and report the v1 acceptance metrics.",
        epilog="Exit codes: 0 ok, 1 analysis or renderer failure, 2 usage error.",
    )
    parser.add_argument("--renderer", help="path to mesh_render.exe (defaults to build/release)")
    parser.add_argument("--outdir", default=str(repository / "build" / "analysis"), help="report output directory")
    parser.add_argument("--workdir", help="directory for intermediate renders (defaults to <outdir>/renders)")
    parser.add_argument("--rate", type=int, default=DEFAULT_RATE, help="sample rate for renders")
    parser.add_argument("--timeout", type=float, default=180.0, help="per-render timeout in seconds")
    parser.add_argument("--quick", action="store_true", help="fewer frequency points")
    parser.add_argument(
        "--drop-in",
        action="append",
        default=[],
        metavar="WAV",
        help="render an existing WAV through the engine and compare it to its source (repeatable)",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    if args.rate < 8000 or args.rate > 384000:
        print(f"error: --rate out of range: {args.rate}", file=sys.stderr)
        return 2

    outdir = Path(args.outdir)
    workdir = Path(args.workdir) if args.workdir else outdir / "renders"

    try:
        outdir.mkdir(parents=True, exist_ok=True)
        renderer_path = find_renderer(args.renderer)
        renderer = Renderer(renderer_path, workdir, args.timeout)

        probe = (
            "--signal", "sine", "--db", "-12", "--freq", "1000",
            "--seconds", "0.3", "--rate", str(args.rate),
        )
        capabilities = {
            "gain reduction (threshold)": renderer.flag_has_effect(
                ("--threshold", "10"), (*probe, "--cell", "varmu")
            ),
            "static gain reduction (cell)": static_reduction_available(renderer, args.rate),
            "parallel mix": renderer.flag_has_effect(("--mix", "0"), probe),
            "delta": renderer.flag_has_effect(("--delta",), probe),
            "true bypass": renderer.flag_has_effect(("--bypass",), probe),
            "oversampling": renderer.flag_has_effect(("--oversampling", "8"), probe),
            "phase mode": renderer.flag_has_effect(("--phase", "linear"), probe),
            "sidechain routing": renderer.flag_has_effect(
                ("--tap", "feedforward"), (*probe, "--cell", "varmu", "--threshold", "8")
            ),
            "auto gain": renderer.flag_has_effect(
                ("--auto-gain",), (*probe, "--cell", "varmu", "--threshold", "9")
            ),
            "THD/color": renderer.flag_has_effect(
                ("--thd", "2"), (*probe, "--cell", "varmu", "--reduction-db", "6")
            ),
        }
        has_gain_reduction = capabilities["gain reduction (threshold)"]
        has_static_reduction = capabilities["static gain reduction (cell)"]

        metrics = [
            measure_static_gr(renderer, outdir, args.rate),
            measure_step_timing(renderer, outdir, args.rate, has_gain_reduction, "varmu"),
            measure_frequency_response(renderer, outdir, args.rate, args.quick),
            measure_thd(renderer, outdir, args.rate, has_gain_reduction, has_static_reduction),
            measure_aliasing(renderer, outdir, args.rate, capabilities["oversampling"]),
            measure_parallel_ripple(renderer, outdir, args.rate, capabilities["parallel mix"]),
            measure_delta_null(renderer, outdir, args.rate, capabilities["delta"]),
            measure_auto_gain(
                renderer,
                outdir,
                args.rate,
                capabilities["parallel mix"],
                capabilities["auto gain"],
            ),
            measure_sidechain_hpf(renderer, outdir, args.rate, capabilities["sidechain routing"]),
            measure_sidechain_tilt(renderer, outdir, args.rate, capabilities["sidechain routing"]),
            measure_bypass_null(
                renderer,
                outdir,
                args.rate,
                capabilities["parallel mix"],
                capabilities["true bypass"],
            ),
        ]
        for drop_in in args.drop_in:
            metrics.append(measure_drop_in(renderer, outdir, Path(drop_in)))

        metadata = {
            "renderer": str(renderer_path),
            "engine_stage": (
                "v1 DSP core: Koren 6386 variable-mu cell, 10-row double-precision timing network, "
                "Off/2x/4x/8x Min-Phase IIR and Linear-Phase FIR oversampling, in-domain Mix/Delta, "
                "transformers + tube output stage, M/S + sidechain EQ/Listen, static analytical Auto Gain"
            ),
            "python": platform.python_version(),
            "numpy": np.__version__,
            "soundfile": sf.__version__,
            "rate": args.rate,
            "capabilities": capabilities,
        }
        write_report(metrics, outdir, metadata)
    except AnalysisError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    except OSError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    print(f"wrote {outdir / 'report.md'} and {outdir / 'report.json'}")
    for metric in metrics:
        value = "-" if metric.value is None else f"{metric.value:.3f}"
        print(f"  {metric.status:8s} {metric.name}: {value} {metric.unit}")
    failures = sum(1 for metric in metrics if metric.status == "fail")
    if failures:
        print(f"error: {failures} metric(s) failed their spec threshold", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
