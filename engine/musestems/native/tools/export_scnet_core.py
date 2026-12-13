"""Export and verify fixed-context SCNet spectral cores on CPU.

The real-valued DFT fallback follows demixr/scnet-executorch, MIT licensed:
Copyright (c) 2026 Demixr contributors.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
"""

from __future__ import annotations

import argparse
from collections import deque
import copy
import hashlib
import importlib.metadata
import json
import math
import os
from pathlib import Path
import sys
import time
from typing import Any

os.environ["CUDA_VISIBLE_DEVICES"] = ""

import numpy as np
import torch
from torch import nn


SOURCE_COMMIT = "5d95bf96b19c3eede63248d171efeca8e3abb948"
WEIGHTS_URL = "https://drive.google.com/file/d/1CdEIIqsoRfHn1SJ7rccPfyYioW3BlXcW/view"
WEIGHTS_LICENSE = "https://github.com/starrytong/SCNet/issues/35#issuecomment-4999873539"


def file_hash(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for part in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(part)
    return result.hexdigest()


class RealFeatureConversion(nn.Module):
    def __init__(self, channels: int, frames: int, inverse: bool):
        super().__init__()
        self.channels = channels
        self.inverse = inverse
        bins = frames // 2 + 1
        time_axis = torch.arange(frames, dtype=torch.float64)
        frequency_axis = torch.arange(bins, dtype=torch.float64)
        angle = 2 * math.pi * frequency_axis[:, None] * time_axis[None, :] / frames
        weights = torch.ones(bins, dtype=torch.float64)
        if inverse:
            weights[1:-1] = 2
            if frames % 2:
                weights[-1] = 2
        scale = weights[:, None] / math.sqrt(frames)
        self.register_buffer("real_matrix", (torch.cos(angle) * scale).float())
        self.register_buffer("imag_matrix", (-torch.sin(angle) * scale).float())

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        if self.inverse:
            real, imag = x[:, :self.channels // 2], x[:, self.channels // 2:]
            return torch.matmul(real, self.real_matrix) + torch.matmul(imag, self.imag_matrix)
        real = torch.matmul(x, self.real_matrix.transpose(0, 1))
        imag = torch.matmul(x, self.imag_matrix.transpose(0, 1))
        return torch.cat((real, imag), dim=1)


class SpectralCore(nn.Module):
    def __init__(self, original: nn.Module, frames: int, replace_fft: bool):
        super().__init__()
        self.encoder = original.encoder
        self.decoder = original.decoder
        self.separation = original.separation_net
        self.sources = len(original.sources)
        self.channels = original.audio_channels * 2
        if replace_fft:
            for index, conversion in enumerate(self.separation.feature_conversion):
                self.separation.feature_conversion[index] = RealFeatureConversion(
                    conversion.channels, frames, conversion.inverse)

    def forward(self, spectrum: torch.Tensor) -> torch.Tensor:
        batch, _, bins, frames = spectrum.shape
        skips, lengths, original_lengths = deque(), deque(), deque()
        value = spectrum
        for encoder in self.encoder:
            value, skip, current_lengths, current_original_lengths = encoder(value)
            skips.append(skip)
            lengths.append(current_lengths)
            original_lengths.append(current_original_lengths)
        value = self.separation(value)
        for fusion, upsample in self.decoder:
            value = fusion(value, skips.pop())
            value = upsample(value, lengths.pop(), original_lengths.pop())
        return value.reshape(batch, self.sources, self.channels, bins, frames)


def prepare(waveform: torch.Tensor, original: nn.Module) -> tuple[torch.Tensor, torch.Tensor, torch.Tensor, int]:
    hop, samples = original.hop_length, waveform.shape[-1]
    padding = hop - samples % hop
    if (samples + padding) // hop % 2 == 0:
        padding += hop
    padded = torch.nn.functional.pad(waveform, (0, padding))
    batch, channels, length = padded.shape
    spectrum = torch.stft(padded.reshape(-1, length), **original.stft_config, return_complex=True)
    spectrum = torch.view_as_real(spectrum)
    spectrum = spectrum.permute(0, 3, 1, 2).reshape(batch, channels * 2, spectrum.shape[1], spectrum.shape[2])
    mean = spectrum.mean(dim=(1, 2, 3), keepdim=True)
    std = spectrum.std(dim=(1, 2, 3), keepdim=True, correction=1)
    return (spectrum - mean) / (1e-5 + std), mean, std, padding


def reconstruct(spectrum: torch.Tensor, mean: torch.Tensor, std: torch.Tensor,
                padding: int, original: nn.Module) -> torch.Tensor:
    batch, sources, complex_channels, bins, frames = spectrum.shape
    denormalized = spectrum * std[:, None] + mean[:, None]
    paired = denormalized.reshape(-1, 2, bins, frames).permute(0, 2, 3, 1)
    complex_spectrum = torch.view_as_complex(paired.contiguous())
    waveform = torch.istft(complex_spectrum, **original.stft_config)
    waveform = waveform.reshape(batch, sources, complex_channels // 2, -1)
    return waveform[..., :-padding]


def parity(actual: torch.Tensor, expected: torch.Tensor) -> dict[str, Any]:
    if actual.shape != expected.shape:
        raise RuntimeError(f"Output shape mismatch: {actual.shape} != {expected.shape}")
    left = actual.double().flatten()
    right = expected.double().flatten()
    error = left - right
    rms = torch.sqrt(right.square().mean())
    left_centered, right_centered = left - left.mean(), right - right.mean()
    scale = left_centered.norm() * right_centered.norm()
    return {"shape": list(actual.shape), "finite": bool(torch.isfinite(actual).all()),
            "maxAbs": float(error.abs().max()), "rmse": float(error.square().mean().sqrt()),
            "relativeRmsError": float(error.square().mean().sqrt() / rms.clamp(min=1e-20)),
            "correlation": float(torch.dot(left_centered, right_centered) / scale.clamp(min=1e-20))}


def load_model(source: Path, checkpoint: Path) -> nn.Module:
    sys.path.insert(0, str(source.resolve()))
    from scnet.SCNet import SCNet

    saved = torch.load(checkpoint, map_location="cpu", weights_only=False)
    state = saved["best_state"]
    state = {key.removeprefix("module."): value for key, value in state.items()}
    model = SCNet().eval().cpu()
    model.load_state_dict(state, strict=True)
    return model


def verify_conversion(original: nn.Module, frames: int) -> list[dict[str, Any]]:
    results = []
    for index, conversion in enumerate(original.separation_net.feature_conversion):
        replacement = RealFeatureConversion(conversion.channels, frames, conversion.inverse)
        channels = conversion.channels if conversion.inverse else conversion.channels // 2
        length = frames // 2 + 1 if conversion.inverse else frames
        sample = torch.randn(1, channels, 3, length)
        difference = parity(replacement(sample), conversion(sample))
        difference.update(index=index, inverse=bool(conversion.inverse))
        results.append(difference)
        if not difference["finite"] or difference["maxAbs"] > 5e-4:
            raise RuntimeError(f"Internal FFT replacement failed: {difference}")
    return results


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--checkpoint", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--seconds", type=float, nargs="+", default=[1.95, 3.9])
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--audio", type=Path)
    parser.add_argument("--skip-export", action="store_true")
    args = parser.parse_args()
    if args.threads < 1 or any(seconds <= 0.1 for seconds in args.seconds):
        parser.error("threads must be positive and contexts must exceed 0.1 seconds")
    import onnx
    import onnxruntime as ort

    torch.set_num_threads(args.threads)
    torch.manual_seed(1729)
    raw = load_model(args.source, args.checkpoint)
    args.output.mkdir(parents=True, exist_ok=True)
    audio: np.ndarray | None = None
    if args.audio:
        import soundfile as sf
        audio, rate = sf.read(args.audio, always_2d=True, dtype="float32")
        if rate != 44100 or audio.shape[1] != 2:
            parser.error("audio fixture must be stereo 44.1 kHz")
    for seconds in args.seconds:
        samples = round(44100 * seconds)
        label = f"scnet-{seconds:g}"
        model_path = args.output / f"{label}.onnx"
        fixtures = [("noise", torch.randn(1, 2, samples) * 0.05)]
        if audio is not None:
            if len(audio) < samples:
                parser.error("audio fixture is shorter than the requested context")
            fixtures.append(("music", torch.from_numpy(audio[:samples].T.copy()).unsqueeze(0)))
        with torch.inference_mode():
            spectrum, mean, std, padding = prepare(fixtures[0][1], raw)
            frames = spectrum.shape[-1]
            if frames % 2:
                raise RuntimeError("Official padding did not produce an even frame count")
            conversion_parity = verify_conversion(raw, frames)
            split = SpectralCore(copy.deepcopy(raw), frames, replace_fft=False).eval()
            portable = SpectralCore(copy.deepcopy(raw), frames, replace_fft=True).eval()
        print(f"Exporting {label}: input={list(spectrum.shape)}, output=[1,4,4,{spectrum.shape[2]},{frames}]", flush=True)
        export_begin = time.perf_counter()
        if not args.skip_export:
            with torch.inference_mode():
                torch.onnx.export(portable, (spectrum,), str(model_path), input_names=["mix_spec"],
                                  output_names=["stems_spec"], opset_version=17, dynamo=False,
                                  do_constant_folding=True, external_data=False)
        metadata = {
            "model_family": "scnet", "context_frames": str(samples), "sample_rate": "44100",
            "nfft": "4096", "hop_length": "1024", "window": "rectangular",
            "right_zero_padding_frames": str(padding), "center": "true", "pad_mode": "reflect",
            "fft_normalized": "true", "std_correction": "1", "normalization_epsilon": "1e-5",
            "sources": ",".join(raw.sources), "complex_channel_order": "L.real,L.imag,R.real,R.imag",
            "source_commit": SOURCE_COMMIT,
        }
        graph = onnx.load(str(model_path))
        onnx.helper.set_model_props(graph, metadata)
        temporary_path = model_path.with_suffix(".metadata.tmp.onnx")
        onnx.save_model(graph, str(temporary_path))
        temporary_path.replace(model_path)
        onnx.checker.check_model(str(model_path))
        options = ort.SessionOptions()
        options.intra_op_num_threads = args.threads
        options.inter_op_num_threads = 1
        session = ort.InferenceSession(str(model_path), options, providers=["CPUExecutionProvider"])
        report: dict[str, Any] = {
            "model": "SCNet standard", "sourceRepository": "https://github.com/starrytong/SCNet",
            "sourceCommit": SOURCE_COMMIT, "checkpoint": str(args.checkpoint.resolve()),
            "checkpointUrl": WEIGHTS_URL, "checkpointSha256": file_hash(args.checkpoint),
            "weightsLicense": "MIT", "weightsLicenseConfirmation": WEIGHTS_LICENSE,
            "parameters": sum(value.numel() for value in raw.parameters()),
            "sampleRate": 44100, "audioChannels": 2, "contextSeconds": seconds,
            "contextFrames": samples, "rightZeroPaddingFrames": padding,
            "paddedWaveformFrames": samples + padding, "sources": list(raw.sources),
            "nfft": 4096, "hopLength": 1024, "windowLength": 4096,
            "window": "rectangular (official window=None)", "center": True, "centerPaddingMode": "reflect",
            "fftNormalized": True, "fftScaling": "ortho, 1/sqrt(4096)",
            "normalization": {"axes": [1, 2, 3], "stdCorrection": 1, "epsilon": 1e-5,
                              "input": "(spectrum - mean) / (std + epsilon)",
                              "output": "normalized_stems * std + mean"},
            "channelOrder": ["L.real", "L.imag", "R.real", "R.imag"],
            "inputNames": ["mix_spec"], "inputShapes": {"mix_spec": list(spectrum.shape)},
            "outputNames": ["stems_spec"], "outputShapes": {"stems_spec": [1, 4, 4, 2049, frames]},
            "nativePostprocessing": "denormalize, complex pairing, centered normalized rectangular iSTFT, remove right zero padding",
            "internalFeatureTransforms": "3 RFFT/IRFFT pairs replaced by fixed real DFT matrices, coefficients generated in float64 then stored float32",
            "customMetadata": metadata,
            "opset": 17, "onnxSha256": file_hash(model_path), "onnxBytes": model_path.stat().st_size,
            "versions": {name: importlib.metadata.version(name) for name in ("torch", "onnx", "onnxruntime", "numpy")},
            "providers": session.get_providers(), "threads": args.threads,
            "exportAndSessionLoadSeconds": time.perf_counter() - export_begin,
            "featureConversionParity": conversion_parity, "fixtures": {},
            "note": "CPU numerical parity only; short-context listening quality and streaming performance are not validated.",
        }
        for fixture_name, waveform in fixtures:
            fixture_begin = time.perf_counter()
            with torch.inference_mode():
                spec, mean, std, fixture_padding = prepare(waveform, raw)
                reference = raw(waveform)
                split_waveform = reconstruct(split(spec), mean, std, fixture_padding, raw)
                portable_output = portable(spec)
                portable_waveform = reconstruct(portable_output, mean, std, fixture_padding, raw)
                runtime_output = session.run(["stems_spec"], {"mix_spec": spec.numpy()})[0]
                actual = reconstruct(torch.from_numpy(runtime_output), mean, std, fixture_padding, raw)
                metrics = {"split": parity(split_waveform, reference),
                           "portableDft": parity(portable_waveform, reference),
                           "onnx": parity(actual, reference),
                           "secondsIncludingReferences": time.perf_counter() - fixture_begin}
                report["fixtures"][fixture_name] = metrics
                np.savez(args.output / f"{label}-{fixture_name}.parity.npz", waveform=waveform.numpy(),
                         inputSpectrum=spec.numpy(), mean=mean.numpy(), std=std.numpy(),
                         reference=reference.numpy(), runtimeSpectrum=runtime_output, runtime=actual.numpy())
            print(json.dumps({"context": seconds, "fixture": fixture_name, **metrics}), flush=True)
            if (not metrics["onnx"]["finite"] or metrics["onnx"]["relativeRmsError"] > 1e-3
                    or metrics["onnx"]["correlation"] < 0.9999):
                raise RuntimeError(f"ONNX waveform parity failed for {label}/{fixture_name}")
        (args.output / f"{label}.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        del session, split, portable
        print(f"RESULT {args.output / (label + '.json')}", flush=True)


if __name__ == "__main__":
    main()
