#!/usr/bin/env python3
"""Mesh measurement and plotting rig.

Renders signals through the headless ``mesh_render`` CLI and measures the v1
acceptance metrics: static gain-reduction curve, step attack/release, frequency
response, THD spectrum, aliasing floor, parallel magnitude ripple, Delta null,
and optional drop-in WAV comparisons.

Ticket 01 ships a passthrough ``mesh_dsp::MeshEngine``. Metrics that need gain
reduction therefore report ``baseline`` status with the measured value instead
of a pass/fail verdict; they become meaningful once the gain cell lands in
tickets 02 and 03.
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
from scipy.signal import hilbert, windows  # noqa: E402

DB_FLOOR = -200.0
DEFAULT_RATE = 48000
STATIC_LEVELS = (-40, -36, -32, -28, -24, -20, -16, -12, -8, -4, 0)
RESPONSE_FREQUENCIES = (20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 15000, 20000)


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


def rms_to_db(samples: np.ndarray) -> float:
    return amplitude_to_db(rms(samples))


def mono(samples: np.ndarray) -> np.ndarray:
    return samples.mean(axis=1) if samples.ndim > 1 else samples


def envelope_db(samples: np.ndarray, rate: int, window_ms: float = 2.0) -> np.ndarray:
    window = max(1, int(rate * window_ms / 1000.0))
    count = max(1, samples.size // window)
    trimmed = samples[: count * window].reshape(count, window)
    levels = np.sqrt(np.mean(np.square(trimmed, dtype=np.float64), axis=1))
    return np.array([amplitude_to_db(float(value)) for value in levels])


# --------------------------------------------------------------------------- #
# Renderer wrapper
# --------------------------------------------------------------------------- #


class Renderer:
    def __init__(self, executable: Path, workdir: Path) -> None:
        self.executable = executable
        self.workdir = workdir
        self.workdir.mkdir(parents=True, exist_ok=True)
        self._counter = 0

    def render(self, label: str, *arguments: str) -> np.ndarray:
        self._counter += 1
        output = self.workdir / f"{self._counter:03d}_{label}.wav"
        command = [str(self.executable), "--out", str(output), *arguments]
        completed = subprocess.run(command, capture_output=True, text=True, check=False)
        if completed.returncode != 0:
            message = completed.stderr.strip() or completed.stdout.strip() or "no output"
            raise AnalysisError(
                f"mesh_render failed with exit {completed.returncode}: {message}"
            )
        if not output.is_file():
            raise AnalysisError(f"mesh_render reported success but wrote no file: {output}")
        samples, _ = sf.read(output, dtype="float64", always_2d=True)
        if samples.size == 0:
            raise AnalysisError(f"rendered file is empty: {output}")
        return samples

    def read(self, path: Path) -> tuple[np.ndarray, int]:
        try:
            samples, rate = sf.read(path, dtype="float64", always_2d=True)
        except (OSError, RuntimeError) as error:
            raise AnalysisError(f"cannot read WAV '{path}': {error}") from error
        return samples, int(rate)


# --------------------------------------------------------------------------- #
# Metrics
# --------------------------------------------------------------------------- #


@dataclass
class Metric:
    name: str
    status: str
    value: float | None
    unit: str
    detail: str
    plot: str | None = None
    extra: dict = field(default_factory=dict)


def measure_static_gr(renderer: Renderer, outdir: Path) -> Metric:
    input_levels: list[float] = []
    output_levels: list[float] = []
    reductions: list[float] = []

    for level in STATIC_LEVELS:
        samples = renderer.render(
            f"gr_{level}",
            "--signal", "sine",
            "--db", str(float(level)),
            "--freq", "1000",
            "--seconds", "0.8",
        )
        signal = mono(samples)
        steady = signal[int(0.6 * signal.size) :]
        output_rms = rms(steady)
        input_rms = amplitude_from_dbfs(level) / math.sqrt(2.0)
        reduction = amplitude_to_db(input_rms) - amplitude_to_db(output_rms)
        input_levels.append(float(level))
        output_levels.append(amplitude_to_db(output_rms))
        reductions.append(float(reduction))

    figure, axis = plt.subplots(figsize=(6.4, 4.8))
    axis.plot(input_levels, input_levels, "--", color="#999999", label="unity")
    axis.plot(input_levels, output_levels, "o-", color="#1f77b4", label="Mesh")
    axis.set_xlabel("Input (dBFS, sine peak)")
    axis.set_ylabel("Output (dBFS, RMS)")
    axis.set_title("Static input/output curve")
    axis.grid(True, alpha=0.3)
    axis.legend(loc="lower right")
    plot = outdir / "static_gr.png"
    figure.tight_layout()
    figure.savefig(plot, dpi=120)
    plt.close(figure)

    max_reduction = max(abs(value) for value in reductions)
    baseline = max_reduction < 0.05
    return Metric(
        name="Static GR curve",
        status="baseline" if baseline else "ok",
        value=float(max_reduction),
        unit="dB max GR",
        detail=(
            "passthrough engine: output equals input, so gain reduction is zero by construction"
            if baseline
            else "static curve captured"
        ),
        plot=plot.name,
        extra={"input_dbfs": input_levels, "output_dbfs": output_levels, "gr_db": reductions},
    )


def measure_step_timing(renderer: Renderer, outdir: Path, rate: int = DEFAULT_RATE) -> Metric:
    level_dbfs = -6.0
    seconds = 3.0
    total = int(seconds * rate)
    rise_index = int(0.25 * total)
    fall_index = int(0.75 * total)

    samples = renderer.render(
        "step",
        "--signal", "step",
        "--db", str(level_dbfs),
        "--freq", "1000",
        "--seconds", str(seconds),
        "--rate", str(rate),
    )
    signal = mono(samples)
    envelope = envelope_db(signal, rate)
    window = max(1, int(rate * 0.002))
    time_axis = np.arange(envelope.size) * window / rate

    # Ideal input envelope in RMS dBFS: the step tone at 10^((db-3.01)/20).
    input_rms_db = level_dbfs - amplitude_to_db(math.sqrt(2.0))
    low_rms_db = input_rms_db - 60.0
    step_db = np.where(
        (np.arange(envelope.size) * window >= rise_index)
        & (np.arange(envelope.size) * window < fall_index),
        input_rms_db,
        low_rms_db,
    )
    gain_reduction = step_db - envelope

    high_plateau = gain_reduction[len(gain_reduction) // 2 : int(0.72 * gain_reduction.size)]
    steady_gr = float(np.median(high_plateau)) if high_plateau.size else 0.0
    baseline = steady_gr < 0.05

    attack_ms: float | None = None
    release_ms: float | None = None
    if not baseline:
        rise_window = rise_index // window
        fall_window = fall_index // window
        fraction = gain_reduction / steady_gr
        attack_ms = _crossing_time_ms(
            fraction,
            slice(max(0, rise_window - 25), min(fraction.size, rise_window + 76)),
            0.1,
            0.9,
            window,
            rate,
        )
        release_ms = _crossing_time_ms(
            fraction,
            slice(max(0, fall_window - 25), min(fraction.size, fall_window + 151)),
            0.9,
            0.1,
            window,
            rate,
        )

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    axis.plot(time_axis, envelope, color="#1f77b4", label="output envelope")
    axis.plot(time_axis, step_db, "--", color="#999999", label="input envelope")
    axis.set_xlabel("Time (s)")
    axis.set_ylabel("Level (dBFS RMS)")
    axis.set_title("Step response envelope")
    axis.grid(True, alpha=0.3)
    axis.legend(loc="lower right")
    plot = outdir / "step_response.png"
    figure.tight_layout()
    figure.savefig(plot, dpi=120)
    plt.close(figure)

    if baseline:
        detail = "no gain reduction detected (passthrough engine); attack/release undefined"
        value = steady_gr
        unit = "dB steady GR"
    else:
        detail = f"steady GR {steady_gr:.2f} dB"
        value = attack_ms
        unit = "ms attack"

    return Metric(
        name="Step attack/release",
        status="baseline" if baseline else "ok",
        value=value,
        unit=unit,
        detail=detail,
        plot=plot.name,
        extra={"steady_gr_db": steady_gr, "attack_ms": attack_ms, "release_ms": release_ms},
    )


def _crossing_time_ms(
    fraction: np.ndarray,
    search: slice,
    start_level: float,
    end_level: float,
    window: int,
    rate: int,
) -> float | None:
    segment = fraction[search]
    low, high = min(start_level, end_level), max(start_level, end_level)
    indices = np.flatnonzero((segment >= low) & (segment <= high))
    if indices.size == 0:
        return None
    start = int(indices[0])
    end = int(indices[-1])
    return float(abs(end - start) * window / rate * 1000.0)


def measure_frequency_response(
    renderer: Renderer, outdir: Path, rate: int = DEFAULT_RATE, quick: bool = False
) -> Metric:
    frequencies = RESPONSE_FREQUENCIES
    if quick:
        frequencies = frequencies[::2]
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
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Magnitude (dB)")
    axis.set_title("Frequency response (threshold 0 dB GR)")
    axis.set_ylim(-3.0, 3.0)
    axis.grid(True, which="both", alpha=0.3)
    plot = outdir / "frequency_response.png"
    figure.tight_layout()
    figure.savefig(plot, dpi=120)
    plt.close(figure)

    deviation = max(abs(value) for value in measured)
    return Metric(
        name="Frequency response",
        status="ok",
        value=float(deviation),
        unit="dB max deviation",
        detail="flatness measured against the -18 dBFS reference tone",
        plot=plot.name,
        extra={"frequencies_hz": list(frequencies), "response_db": measured},
    )


def measure_thd(renderer: Renderer, outdir: Path, rate: int = DEFAULT_RATE) -> Metric:
    fundamental_hz = 1000.0
    level_dbfs = -12.0
    samples = renderer.render(
        "thd",
        "--signal", "sine",
        "--db", str(level_dbfs),
        "--freq", str(fundamental_hz),
        "--seconds", "1.0",
        "--rate", str(rate),
    )
    signal = mono(samples)[int(0.1 * rate) :]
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
    thd_percent = 100.0 * total / fundamental if fundamental > 0.0 else 0.0

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    axis.semilogx(bins[1:], [amplitude_to_db(value) for value in magnitudes[1:]], color="#1f77b4")
    for frequency in harmonic_frequencies[:4]:
        axis.axvline(frequency, color="#ff7f0e", linestyle=":", alpha=0.6)
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Amplitude (dBFS)")
    axis.set_title(f"THD spectrum @ {level_dbfs:.0f} dBFS, 1 kHz")
    axis.set_xlim(20, 20000)
    axis.set_ylim(-160, 5)
    axis.grid(True, which="both", alpha=0.3)
    plot = outdir / "thd_spectrum.png"
    figure.tight_layout()
    figure.savefig(plot, dpi=120)
    plt.close(figure)

    return Metric(
        name="THD spectrum",
        status="ok",
        value=float(thd_percent),
        unit="% THD",
        detail="harmonics 2..10 relative to the 1 kHz fundamental",
        plot=plot.name,
        extra={"harmonic_frequencies_hz": harmonic_frequencies, "thd_percent": thd_percent},
    )


def measure_aliasing(renderer: Renderer, outdir: Path, rate: int = DEFAULT_RATE) -> Metric:
    tone_hz = 10000.0
    level_dbfs = -6.0
    samples = renderer.render(
        "alias",
        "--signal", "sine",
        "--db", str(level_dbfs),
        "--freq", str(tone_hz),
        "--seconds", "1.0",
        "--rate", str(rate),
    )
    signal = mono(samples)[int(0.1 * rate) :]
    window = windows.blackmanharris(int(0.5 * rate))
    segment = signal[: window.size] * window
    magnitudes = 2.0 * np.abs(np.fft.rfft(segment)) / float(np.sum(window))
    bins = np.fft.rfftfreq(window.size, d=1.0 / rate)
    levels = np.array([amplitude_to_db(value) for value in magnitudes])

    excluded = np.abs(bins - tone_hz) < 500.0
    candidates = levels[~excluded]
    floor = float(np.max(candidates)) if candidates.size else DB_FLOOR

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    axis.plot(bins[1:], levels[1:], color="#1f77b4", linewidth=0.8)
    axis.axvspan(tone_hz - 500.0, tone_hz + 500.0, color="#ff7f0e", alpha=0.12, label="excluded tone")
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Amplitude (dBFS)")
    axis.set_title("Aliasing floor @ 10 kHz, -6 dBFS")
    axis.set_ylim(-200, 5)
    axis.grid(True, alpha=0.3)
    axis.legend(loc="lower left")
    plot = outdir / "aliasing_floor.png"
    figure.tight_layout()
    figure.savefig(plot, dpi=120)
    plt.close(figure)

    return Metric(
        name="Aliasing floor",
        status="ok",
        value=floor,
        unit="dBFS worst non-tone bin",
        detail="10 kHz at -6 dBFS, tone region excluded",
        plot=plot.name,
        extra={"tone_hz": tone_hz, "floor_dbfs": floor},
    )


def measure_parallel_ripple(renderer: Renderer, outdir: Path, rate: int = DEFAULT_RATE) -> Metric:
    level_dbfs = -18.0
    samples = renderer.render(
        "ripple",
        "--signal", "sweep",
        "--db", str(level_dbfs),
        "--sweep-start", "20",
        "--sweep-end", "20000",
        "--seconds", "3.0",
        "--rate", str(rate),
        "--mix", "0.5",
    )
    signal = mono(samples)
    envelope = np.abs(hilbert(signal))
    trim = max(1, int(0.05 * envelope.size))
    core = envelope[trim:-trim]
    levels = np.array([amplitude_to_db(float(value)) for value in core])
    ripple = float(np.percentile(levels, 95) - np.percentile(levels, 5))

    time_axis = np.arange(signal.size) / rate
    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    axis.plot(time_axis[trim:-trim], levels, color="#9467bd", linewidth=0.8)
    axis.axhline(float(np.percentile(levels, 95)), color="#ff7f0e", linestyle="--", label="p95")
    axis.axhline(float(np.percentile(levels, 5)), color="#ff7f0e", linestyle="--", label="p5")
    axis.set_xlabel("Time (s)")
    axis.set_ylabel("Envelope (dB)")
    axis.set_title("Parallel 50% mix magnitude ripple (sweep)")
    axis.grid(True, alpha=0.3)
    axis.legend(loc="lower right")
    plot = outdir / "parallel_ripple.png"
    figure.tight_layout()
    figure.savefig(plot, dpi=120)
    plt.close(figure)

    return Metric(
        name="Parallel magnitude ripple",
        status="ok",
        value=ripple,
        unit="dB p95-p5",
        detail="20 Hz-20 kHz sweep at Mix = 50%",
        plot=plot.name,
        extra={"ripple_db": ripple},
    )


def measure_delta_null(renderer: Renderer, outdir: Path, rate: int = DEFAULT_RATE) -> Metric:
    common = (
        "--signal", "pink",
        "--db", "-18",
        "--seed", "7",
        "--seconds", "2.0",
        "--rate", str(rate),
    )
    wet = renderer.render("delta_off", *common)
    delta = renderer.render("delta_on", *common, "--delta")

    length = min(wet.shape[0], delta.shape[0])
    difference = mono(delta[:length]) - mono(wet[:length])
    reference = rms(mono(wet[:length]))
    null_depth = amplitude_to_db(rms(difference)) - amplitude_to_db(reference)

    figure, axis = plt.subplots(figsize=(7.2, 4.2))
    window = windows.hann(min(length, int(0.5 * rate)))
    for label, signal, color in (("wet", mono(wet), "#1f77b4"), ("delta", mono(delta), "#d62728")):
        magnitudes = 2.0 * np.abs(np.fft.rfft(signal[: window.size] * window)) / float(np.sum(window))
        bins = np.fft.rfftfreq(window.size, d=1.0 / rate)
        axis.semilogx(bins[1:], [amplitude_to_db(value) for value in magnitudes[1:]], color=color, label=label)
    axis.set_xlabel("Frequency (Hz)")
    axis.set_ylabel("Amplitude (dBFS)")
    axis.set_title("Delta null (pink noise)")
    axis.set_xlim(20, 20000)
    axis.set_ylim(-160, 0)
    axis.grid(True, which="both", alpha=0.3)
    axis.legend(loc="lower left")
    plot = outdir / "delta_null.png"
    figure.tight_layout()
    figure.savefig(plot, dpi=120)
    plt.close(figure)

    identical = rms(difference) <= 0.0
    return Metric(
        name="Delta null",
        status="baseline" if identical else "ok",
        value=None if identical else null_depth,
        unit="dB null depth",
        detail=(
            "Delta is not implemented in the scaffold; wet and Delta renders are identical"
            if identical
            else "wet minus dry residual measured"
        ),
        plot=plot.name,
        extra={"null_db": null_depth},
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
    plot = outdir / f"drop_in_{path.stem}.png"
    figure.tight_layout()
    figure.savefig(plot, dpi=120)
    plt.close(figure)

    return Metric(
        name=f"Drop-in null: {path.name}",
        status="ok",
        value=null_depth,
        unit="dB null vs source",
        detail=f"{path.name} @ {rate} Hz, {source.shape[1]} channel(s)",
        plot=plot.name,
    )


# --------------------------------------------------------------------------- #
# Report
# --------------------------------------------------------------------------- #


def write_report(metrics: list[Metric], outdir: Path, metadata: dict) -> None:
    (outdir / "report.json").write_text(
        json.dumps({"metadata": metadata, "metrics": [asdict(metric) for metric in metrics]}, indent=2),
        encoding="utf-8",
    )

    lines = [
        "# Mesh analysis report",
        "",
        f"Renderer: `{metadata['renderer']}`",
        f"Engine stage: {metadata['engine_stage']}",
        f"Python: {metadata['python']} / numpy {metadata['numpy']} / soundfile {metadata['soundfile']}",
        "",
        "| Metric | Status | Value | Unit | Detail |",
        "|---|---|---|---|---|",
    ]
    for metric in metrics:
        value = "-" if metric.value is None else f"{metric.value:.3f}"
        lines.append(f"| {metric.name} | {metric.status} | {value} | {metric.unit} | {metric.detail} |")

    baseline_count = sum(1 for metric in metrics if metric.status == "baseline")
    lines.extend(
        [
            "",
            "## Notes",
            "",
            "Ticket 01 ships a sanitizing passthrough `MeshEngine`. "
            f"{baseline_count} metric(s) are marked **baseline** because the gain cell, "
            "sidechain and parallel path do not exist yet; their values are measured, "
            "not asserted, and become pass/fail criteria from ticket 02 onward.",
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
    outdir.mkdir(parents=True, exist_ok=True)

    try:
        renderer_path = find_renderer(args.renderer)
        renderer = Renderer(renderer_path, workdir)

        metrics = [
            measure_static_gr(renderer, outdir),
            measure_step_timing(renderer, outdir, args.rate),
            measure_frequency_response(renderer, outdir, args.rate, args.quick),
            measure_thd(renderer, outdir, args.rate),
            measure_aliasing(renderer, outdir, args.rate),
            measure_parallel_ripple(renderer, outdir, args.rate),
            measure_delta_null(renderer, outdir, args.rate),
        ]
        for drop_in in args.drop_in:
            metrics.append(measure_drop_in(renderer, outdir, Path(drop_in)))

        metadata = {
            "renderer": str(renderer_path),
            "engine_stage": "ticket 01 scaffold (sanitizing passthrough)",
            "python": platform.python_version(),
            "numpy": np.__version__,
            "soundfile": sf.__version__,
            "rate": args.rate,
        }
        write_report(metrics, outdir, metadata)
    except AnalysisError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    print(f"wrote {outdir / 'report.md'} and {outdir / 'report.json'}")
    for metric in metrics:
        value = "-" if metric.value is None else f"{metric.value:.3f}"
        print(f"  {metric.status:8s} {metric.name}: {value} {metric.unit}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
