"""Compare paced multi-hop HT-Demucs profiles without changing the Qt client."""

from __future__ import annotations

import argparse
import atexit
import hashlib
import importlib.metadata
import json
import locale
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import threading
import time
from typing import Any

import numpy as np
import soundfile as sf


def distribution(values: list[float]) -> dict[str, float | int | None]:
    if not values:
        return {"count": 0, "mean": None, "p50": None, "p95": None, "p99": None, "max": None}
    data = np.asarray(values, dtype=np.float64)
    return {"count": len(data), "mean": float(data.mean()), **{
        name: float(np.percentile(data, percentile))
        for name, percentile in (("p50", 50), ("p95", 95), ("p99", 99), ("max", 100))
    }}


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


class Telemetry:
    def __init__(self, gpu: str, interval_ms: int):
        self.gpu = gpu
        self.interval_ms = interval_ms
        self.samples: list[dict[str, Any]] = []
        self.error: str | None = None
        self.process: subprocess.Popen[str] | None = None
        self.thread: threading.Thread | None = None

    def start(self) -> None:
        binary = shutil.which("nvidia-smi")
        if not binary:
            self.error = "nvidia-smi was not found; GPU telemetry is unavailable."
            return
        flags = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
        try:
            self.process = subprocess.Popen([
                binary, f"--id={self.gpu}",
                "--query-gpu=index,utilization.gpu,utilization.memory,memory.used,power.draw",
                "--format=csv,noheader,nounits", f"--loop-ms={self.interval_ms}",
            ], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, creationflags=flags)
            self.thread = threading.Thread(target=self._read, daemon=True)
            self.thread.start()
            atexit.register(self._close)
        except OSError as error:
            self.error = repr(error)

    def _read(self) -> None:
        assert self.process is not None and self.process.stdout is not None
        keys = ("gpuIndex", "gpuUtilizationPercent", "memoryUtilizationPercent", "memoryMiB", "powerWatts")
        for line in self.process.stdout:
            fields = [field.strip() for field in line.split(",")]
            if len(fields) != len(keys):
                continue
            sample: dict[str, Any] = {"monotonic": time.perf_counter()}
            for key, value in zip(keys, fields):
                try:
                    sample[key] = float(value)
                except ValueError:
                    sample[key] = None
            self.samples.append(sample)

    def _close(self) -> None:
        if self.process is not None:
            if self.process.poll() is None:
                self.process.terminate()
            try:
                self.process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=3)
            if self.thread:
                self.thread.join(timeout=3)
            if self.process.stderr:
                message = self.process.stderr.read().strip()
                if message:
                    self.error = message

    def stop(self, begin: float, end: float) -> dict[str, Any]:
        self._close()
        atexit.unregister(self._close)
        samples = [sample for sample in self.samples if begin <= sample["monotonic"] <= end]
        for sample in samples:
            sample["timeSeconds"] = sample.pop("monotonic") - begin
        result: dict[str, Any] = {"scope": "whole GPU device, not process-specific", "samples": samples}
        if self.error:
            result["error"] = self.error
        for key in ("gpuUtilizationPercent", "memoryUtilizationPercent", "memoryMiB", "powerWatts"):
            result[key] = distribution([sample[key] for sample in samples if sample[key] is not None])
        return result


def compare_audio(candidate: dict[str, Any], reference: dict[str, Any], start: int,
                  half_width: int, sources: list[str]) -> dict[str, Any]:
    stop = min(candidate["writtenFrames"], reference["writtenFrames"])
    if stop <= start:
        raise ValueError("The common output is too short after the startup exclusion.")
    positions = np.asarray(candidate["boundaries"], dtype=np.int64)
    positions = positions[(positions > start) & (positions < stop)]
    selected: list[np.ndarray] = []
    for position in positions:
        selected.append(np.arange(max(start, position - half_width), min(stop, position + half_width)))
    indices = np.unique(np.concatenate(selected)) if selected else np.empty(0, dtype=np.int64)
    result: dict[str, Any] = {
        "reference": "K=1 output, not ground truth separated sources",
        "startFrame": start, "endFrame": stop, "boundaryHalfWidthFrames": half_width,
        "boundaryCount": len(positions), "metrics": {},
    }
    for index, source in enumerate(sources):
        left = candidate["stems"][index, :, start:stop].astype(np.float64)
        right = reference["stems"][index, :, start:stop].astype(np.float64)
        error = left - right
        reference_energy = float(np.mean(right ** 2))
        error_energy = float(np.mean(error ** 2))
        left_flat, right_flat = left.ravel(), right.ravel()
        left_centered = left_flat - left_flat.mean()
        right_centered = right_flat - right_flat.mean()
        denominator = float(np.linalg.norm(left_centered) * np.linalg.norm(right_centered))
        metric: dict[str, Any] = {
            "referenceRms": reference_energy ** 0.5,
            "differenceRms": error_energy ** 0.5,
            "relativeRmsError": (error_energy / max(reference_energy, 1e-20)) ** 0.5,
            "referenceRatioDb": 10 * float(np.log10(max(reference_energy, 1e-20) / max(error_energy, 1e-20))),
            "correlation": float(np.dot(left_centered, right_centered) / denominator) if denominator > 1e-20 else None,
        }
        if len(indices):
            boundary_reference = reference["stems"][index][:, indices].astype(np.float64)
            boundary_error = candidate["stems"][index][:, indices].astype(np.float64) - boundary_reference
            metric["boundaryRelativeRmsError"] = float(np.sqrt(
                np.mean(boundary_error ** 2) / max(float(np.mean(boundary_reference ** 2)), 1e-20)))
        if len(positions):
            candidate_jumps = candidate["stems"][index][:, positions] - candidate["stems"][index][:, positions - 1]
            reference_jumps = reference["stems"][index][:, positions] - reference["stems"][index][:, positions - 1]
            metric["joinJumpDifferenceRms"] = float(np.sqrt(np.mean((candidate_jumps - reference_jumps) ** 2)))
        result["metrics"][source] = metric
    return result


def run_profile(model: Any, audio: np.ndarray, segment: int, hop: int, window: int,
                factor: int, args: argparse.Namespace) -> dict[str, Any]:
    import torch

    rate, block = 44100, hop * factor
    extra_history = window + {23: -3, 93: 0, 186: 4}[args.latency] * hop - hop
    readout = segment - block - extra_history
    if readout < 0:
        raise ValueError("The context is too short for this output block and latency.")
    with torch.inference_mode():
        history = torch.zeros(2, segment, device=args.device)
    estimates = np.zeros((4, 2, len(audio)), dtype=np.float32)
    mixture = np.zeros((2, len(audio)), dtype=np.float32)
    boundaries: list[int] = []
    timeline: list[dict[str, Any]] = []
    forward_gpu_ms: list[float] = []
    forward_wall_ms: list[float] = []
    pipeline_ms: list[float] = []
    written = 0
    mixture_error = 0.0
    start_event, stop_event = torch.cuda.Event(enable_timing=True), torch.cuda.Event(enable_timing=True)
    telemetry = Telemetry(args.nvidia_gpu, args.sample_ms)
    telemetry.start()
    cpu_begin = time.process_time()
    begin = time.perf_counter()
    with torch.inference_mode():
        for end_frame in range(block, len(audio) + 1, block):
            scheduled = begin + end_frame / rate
            if not args.unpaced:
                remaining = scheduled - time.perf_counter()
                if remaining > 0:
                    time.sleep(remaining)
            step_begin = time.perf_counter()
            chunk = torch.from_numpy(audio[end_frame - block:end_frame].T.copy()).to(args.device)
            history = torch.cat((history[:, block:], chunk), dim=1)
            torch.cuda.synchronize()
            forward_begin = time.perf_counter()
            start_event.record()
            separated = model(history.unsqueeze(0))[0]
            stop_event.record()
            stop_event.synchronize()
            forward_wall = (time.perf_counter() - forward_begin) * 1000
            gpu_ms = start_event.elapsed_time(stop_event)
            packet = torch.cat((separated[..., readout:readout + block],
                                history[:, readout:readout + block].unsqueeze(0)), dim=0)
            packet_cpu = packet.cpu().numpy()
            if packet_cpu.shape != (5, 2, block) or not np.isfinite(packet_cpu).all():
                raise RuntimeError("Invalid output packet shape or non-finite samples.")
            source_start = end_frame - block - extra_history
            source_end = end_frame - extra_history
            valid_start, valid_end = max(0, source_start), min(len(audio), source_end)
            if valid_end > valid_start:
                if valid_start != written:
                    raise RuntimeError(f"Output discontinuity: expected {written}, got {valid_start}.")
                offset = valid_start - source_start
                count = valid_end - valid_start
                if written:
                    boundaries.append(written)
                estimates[..., valid_start:valid_end] = packet_cpu[:4, :, offset:offset + count]
                mixture[:, valid_start:valid_end] = packet_cpu[4, :, offset:offset + count]
                mixture_error = max(mixture_error, float(np.max(np.abs(
                    packet_cpu[4, :, offset:offset + count] - audio[valid_start:valid_end].T))))
                written = valid_end
            completed = time.perf_counter()
            elapsed_ms = (completed - step_begin) * 1000
            forward_gpu_ms.append(gpu_ms)
            forward_wall_ms.append(forward_wall)
            pipeline_ms.append(elapsed_ms)
            timeline.append({
                "inputEndFrame": end_frame, "outputStartFrame": valid_start,
                "outputEndFrame": max(valid_start, valid_end), "forwardGpuMs": gpu_ms,
                "forwardWallMs": forward_wall, "pipelineMs": elapsed_ms,
                "completionTimeSeconds": completed - begin,
                "inputScheduleLatenessMs": max(0.0, completed - scheduled) * 1000 if not args.unpaced else None,
                "oldestOutputAgeMs": (completed - begin - valid_start / rate) * 1000 if valid_end > valid_start else None,
                "newestOutputAgeMs": (completed - begin - valid_end / rate) * 1000 if valid_end > valid_start else None,
            })
    finish = time.perf_counter()
    cpu_seconds = time.process_time() - cpu_begin
    gpu_telemetry = telemetry.stop(begin, finish)
    elapsed, duration = finish - begin, len(audio) / rate
    logical_cpus = os.cpu_count() or 1
    stats = {
        "factor": factor, "inputFrames": len(audio), "writtenFrames": written,
        "contextFrames": segment, "stepFrames": block, "stepMs": block / rate * 1000,
        "extraReadoutHistoryFrames": extra_history, "readoutStart": readout,
        "sourceDurationSeconds": duration, "wallSeconds": elapsed,
        "mode": "unpaced file throughput" if args.unpaced else "paced simulated input",
        "forwardCalls": len(timeline), "forwardGpuMs": distribution(forward_gpu_ms),
        "forwardWallMs": distribution(forward_wall_ms), "pipelineMs": distribution(pipeline_ms),
        "pipelineDeadlineMisses": sum(value > block / rate * 1000 for value in pipeline_ms),
        "inputScheduleLatenessMs": distribution([step["inputScheduleLatenessMs"] for step in timeline
                                                  if step["inputScheduleLatenessMs"] is not None]),
        "forwardGpuDutyPercentOfSourceDuration": sum(forward_gpu_ms) / (duration * 1000) * 100,
        "cpuProcessCorePercent": cpu_seconds / elapsed * 100,
        "cpuProcessMachinePercent": cpu_seconds / elapsed / logical_cpus * 100,
        "logicalCpuCount": logical_cpus, "mixtureMaxAbsoluteAlignmentError": mixture_error,
        "gpuTelemetry": gpu_telemetry,
    }
    return {"stats": stats, "writtenFrames": written, "stems": estimates[..., :written],
            "mixture": mixture[:, :written], "timeline": timeline, "boundaries": boundaries}


def main() -> None:
    root = Path(__file__).resolve().parents[3]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, default=root / "build/research/vocal-focus-pipa/input-104-125.wav")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--cache", type=Path, default=root / "build/research/realtime-source-rhythm")
    parser.add_argument("--context", type=float, default=3.9)
    parser.add_argument("--factors", type=int, nargs="+", default=[1, 2, 4, 8])
    parser.add_argument("--seconds", type=float, default=30.0)
    parser.add_argument("--latency", type=int, choices=[23, 93, 186], default=23)
    parser.add_argument("--threads", type=int, default=8)
    parser.add_argument("--warmup", type=int, default=30)
    parser.add_argument("--device", default="cuda:0")
    parser.add_argument("--nvidia-gpu", default="0")
    parser.add_argument("--sample-ms", type=int, default=200)
    parser.add_argument("--startup-exclusion", type=float, default=3.9)
    parser.add_argument("--boundary-half-width", type=int, default=64)
    parser.add_argument("--compile", action="store_true")
    parser.add_argument("--unpaced", action="store_true")
    args = parser.parse_args()
    factors = sorted(set(args.factors))
    if 1 not in factors or any(factor not in (1, 2, 4, 8) for factor in factors):
        parser.error("factors must include 1 and contain only 1, 2, 4, 8")
    if (args.seconds <= 0 or args.sample_ms < 100 or args.warmup < 1 or args.threads < 1
            or args.startup_exclusion < 0 or args.boundary_half_width < 1):
        parser.error("seconds, warmup, threads and boundary width must be positive; sample-ms must be at least 100")
    output, cache = args.output.resolve(), args.cache.resolve()
    if (output / "results.json").exists():
        parser.error("results.json already exists; choose a new output directory")
    checkpoint = cache / "torch-cache/hub/checkpoints/955717e8-8726e21a.th"
    if not checkpoint.is_file():
        parser.error(f"Existing HT-Demucs checkpoint is required; no download is performed: {checkpoint}")
    os.environ["TORCH_HOME"] = str(cache / "torch-cache")
    os.environ["HF_HUB_OFFLINE"] = "1"
    os.environ.setdefault("TORCHINDUCTOR_CACHE_DIR", str(cache / "inductor-cache"))
    import torch
    from demucs.states import load_model

    torch.set_num_threads(args.threads)
    torch.set_float32_matmul_precision("high")
    if not torch.cuda.is_available():
        parser.error("This experiment requires a CUDA GPU; no CPU fallback is used")
    torch.cuda.set_device(args.device)
    with sf.SoundFile(args.input) as stream:
        rate, channels = stream.samplerate, stream.channels
        if rate != 44100 or channels != 2:
            parser.error("Use a 44.1 kHz stereo WAV input to isolate the cadence variable")
        audio = stream.read(min(stream.frames, round(args.seconds * rate)), dtype="float32", always_2d=True)
    if not np.isfinite(audio).all():
        parser.error("The input contains non-finite samples")
    raw = load_model(checkpoint)
    raw.register_buffer("hann_window", torch.hann_window(raw.nfft))
    raw.segment = args.context
    raw.eval().to(args.device)
    segment, hop, window = raw.valid_length(0), raw.hop_length, raw.nfft
    common_step = max(factors) * hop
    audio = audio[:len(audio) // common_step * common_step]
    startup = round(args.startup_exclusion * rate)
    if len(audio) <= max(startup, segment) + 2 * common_step:
        parser.error("Input is too short for a meaningful post-startup comparison")
    if args.compile and os.name == "nt":
        from torch._inductor import cpp_builder
        compiler_text = subprocess.check_output(["cl", "/help"], stderr=subprocess.STDOUT,
                                                creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            compiler_text.decode("utf-8")
            encoding = "utf-8"
        except UnicodeDecodeError:
            encoding = locale.getencoding()
        cpp_builder.SUBPROCESS_DECODE_ARGS = (encoding, "replace")
    model = torch.compile(raw, dynamic=False) if args.compile else raw
    print(f"Warming {'compiled' if args.compile else 'eager'} model; GPU time is excluded from profile telemetry.", flush=True)
    warm_begin = time.perf_counter()
    with torch.inference_mode():
        warm = torch.zeros(1, 2, segment, device=args.device)
        count = min(segment, len(audio))
        warm[..., -count:] = torch.from_numpy(audio[:count].T.copy()).to(args.device)
        for _ in range(args.warmup):
            model(warm)
        torch.cuda.synchronize()
    warm_seconds = time.perf_counter() - warm_begin
    output.mkdir(parents=True, exist_ok=True)
    results: dict[int, dict[str, Any]] = {}
    summary: dict[str, Any] = {
        "input": str(args.input.resolve()), "inputSha256": sha256(args.input),
        "checkpoint": str(checkpoint), "checkpointSha256": sha256(checkpoint),
        "platform": platform.platform(), "python": sys.version,
        "versions": {name: importlib.metadata.version(name) for name in ("torch", "demucs", "numpy", "soundfile")},
        "gpu": torch.cuda.get_device_name(), "cuda": torch.version.cuda,
        "sampleRate": rate, "sources": list(raw.sources), "contextFrames": segment,
        "baseHopFrames": hop, "windowFrames": window, "compile": args.compile,
        "warmupSeconds": warm_seconds, "dtype": "float32 with matmul precision high",
        "requestedLatencySetting": args.latency,
        "note": "Development-only Python experiment. This is not the shipping Qt backend. K=1 is an estimate reference, not source ground truth.",
        "profiles": {},
    }
    for factor in factors:
        print(f"Paced profile K={factor}, step={factor * hop / rate * 1000:.1f} ms", flush=True)
        result = run_profile(model, audio, segment, hop, window, factor, args)
        results[factor] = result
        folder = output / f"k{factor}"
        folder.mkdir(exist_ok=True)
        sf.write(folder / "mixture.wav", result["mixture"].T, rate, subtype="FLOAT")
        for index, source in enumerate(raw.sources):
            sf.write(folder / f"{source}.wav", result["stems"][index].T, rate, subtype="FLOAT")
        with (folder / "timeline.jsonl").open("w", encoding="utf-8", newline="\n") as stream:
            for row in result["timeline"]:
                stream.write(json.dumps(row, ensure_ascii=False) + "\n")
        comparison = compare_audio(result, results[1], startup, args.boundary_half_width, list(raw.sources))
        summary["profiles"][str(factor)] = {**result["stats"], "comparison": comparison}
        (output / "results.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
        compact = {"K": factor, "forwardGpuMs": result["stats"]["forwardGpuMs"],
                   "gpuUtilizationPercent": result["stats"]["gpuTelemetry"]["gpuUtilizationPercent"],
                   "cpuProcessMachinePercent": result["stats"]["cpuProcessMachinePercent"],
                   "outputFrames": result["writtenFrames"]}
        print(json.dumps(compact), flush=True)
    print(f"RESULT {output / 'results.json'}", flush=True)


if __name__ == "__main__":
    main()
