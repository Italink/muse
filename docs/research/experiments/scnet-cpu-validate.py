"""Validate SCNet FP32/FP16 artifacts and time CPU-only inference."""

from __future__ import annotations

import argparse
import importlib.util
import json
import os
from pathlib import Path
import time
from types import SimpleNamespace

os.environ["CUDA_VISIBLE_DEVICES"] = ""

import numpy as np
import onnxruntime as ort
import torch


def stats(values: list[float]) -> dict[str, float]:
    return {name: float(np.percentile(values, percentile))
            for name, percentile in (("p50", 50), ("p95", 95), ("max", 100))}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--models", type=Path, required=True)
    parser.add_argument("--seconds", type=float, nargs="+", required=True)
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--iterations", type=int, default=7)
    args = parser.parse_args()
    if args.threads < 1 or args.iterations < 1:
        parser.error("threads and iterations must be positive")
    torch.set_num_threads(args.threads)
    path = Path(__file__).with_name("export-scnet-core.py")
    spec = importlib.util.spec_from_file_location("scnet_export_contract", path)
    helpers = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(helpers)
    original = SimpleNamespace(hop_length=1024, stft_config={
        "n_fft": 4096, "hop_length": 1024, "win_length": 4096,
        "center": True, "normalized": True,
    })
    report = []
    for seconds in args.seconds:
        base = f"scnet-{seconds:g}"
        metadata = json.loads((args.models / f"{base}.json").read_text(encoding="utf-8"))
        for precision, suffix in (("FP32", ""), ("FP16 with float32 I/O", "-fp16")):
            model_path = args.models / f"{base}{suffix}.onnx"
            options = ort.SessionOptions()
            options.intra_op_num_threads = args.threads
            options.inter_op_num_threads = 1
            options.add_session_config_entry("session.intra_op.allow_spinning", "0")
            options.add_session_config_entry("session.inter_op.allow_spinning", "0")
            session = ort.InferenceSession(str(model_path), options, providers=["CPUExecutionProvider"])
            entry = {"contextSeconds": seconds, "precision": precision, "model": str(model_path.resolve()),
                     "contextFrames": metadata["contextFrames"], "inputShapes": metadata["inputShapes"],
                     "providers": session.get_providers(), "threads": args.threads, "fixtures": {},
                     "note": "CPU-only ORT may promote FP16 to FP32; these timings are not GPU or low-end-machine claims."}
            for fixture in ("noise", "music"):
                values = np.load(args.models / f"{base}-{fixture}.parity.npz")
                with torch.inference_mode():
                    output = session.run(["stems_spec"], {"mix_spec": values["inputSpectrum"]})[0]
                    actual = helpers.reconstruct(torch.from_numpy(output), torch.from_numpy(values["mean"]),
                                                 torch.from_numpy(values["std"]),
                                                 metadata["rightZeroPaddingFrames"], original)
                    metrics = {"vsOfficialForward": helpers.parity(actual, torch.from_numpy(values["reference"])),
                               "vsFp32Onnx": helpers.parity(actual, torch.from_numpy(values["runtime"]))}
                entry["fixtures"][fixture] = metrics
                if not metrics["vsOfficialForward"]["finite"]:
                    raise RuntimeError(f"Non-finite CPU output: {base}/{precision}/{fixture}")
            values = np.load(args.models / f"{base}-music.parity.npz")
            with torch.inference_mode():
                waveform = torch.from_numpy(values["waveform"])
                for _ in range(2):
                    session.run(["stems_spec"], {"mix_spec": values["inputSpectrum"]})
                core_times, pipeline_times = [], []
                for _ in range(args.iterations):
                    begin = time.perf_counter()
                    spectrum, mean, std, padding = helpers.prepare(waveform, original)
                    core_begin = time.perf_counter()
                    output = session.run(["stems_spec"], {"mix_spec": spectrum.numpy()})[0]
                    core_times.append((time.perf_counter() - core_begin) * 1000)
                    helpers.reconstruct(torch.from_numpy(output), mean, std, padding, original)
                    pipeline_times.append((time.perf_counter() - begin) * 1000)
            entry["cpuOnnxCoreMs"] = stats(core_times)
            entry["cpuPythonFftFullOutputPipelineMs"] = stats(pipeline_times)
            entry["iterations"] = args.iterations
            report.append(entry)
            print(json.dumps({"context": seconds, "precision": precision,
                              "music": entry["fixtures"]["music"], "coreMs": entry["cpuOnnxCoreMs"],
                              "pythonFftPipelineMs": entry["cpuPythonFftFullOutputPipelineMs"]}), flush=True)
            del session
    (args.models.parent / "cpu-validation.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(f"RESULT {args.models.parent / 'cpu-validation.json'}", flush=True)


if __name__ == "__main__":
    main()
