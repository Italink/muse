"""Export the real-valued HT-Demucs core; FFT stays in the native host.

The runtime consumes ONNX only. Python and PyTorch are build-time tools.
The split follows sevagh/demucs.onnx (MIT), commit
81fa192e6fcc88e35e887f6e6ccce91227f4e6f5.
"""

import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import sys
import time
import types


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        while block := source.read(1024 * 1024):
            digest.update(block)
    return digest.hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--cache", type=Path, required=True)
    parser.add_argument("--checkpoint", type=Path)
    parser.add_argument("--demucs-site", type=Path)
    parser.add_argument("--seconds", type=float, default=3.9)
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--verify-only", action="store_true")
    args = parser.parse_args()
    if args.demucs_site:
        sys.path.insert(0, str(args.demucs_site.resolve()))
    os.environ["TORCH_HOME"] = str(args.cache.resolve())
    os.environ["HF_HUB_OFFLINE"] = "1"

    import numpy as np
    import onnx
    import onnxruntime as ort
    import torch
    from demucs import pretrained

    torch.set_num_threads(args.threads)
    torch.backends.mha.set_fastpath_enabled(False)
    torch.manual_seed(1729)
    if args.checkpoint:
        from demucs.states import load_model
        original = load_model(args.checkpoint).eval().cpu()
    else:
        original = pretrained.get_model("htdemucs").models[0].eval().cpu()
    original.segment = args.seconds
    samples = int(args.seconds * original.samplerate)

    class Core(torch.nn.Module):
        def __init__(self, model):
            super().__init__()
            self.model = model
            self.spectrum = None
            self.frequency = None
            owner = self

            def spec(model_self, mix):
                return owner.spectrum

            def magnitude(model_self, value):
                return value

            def mask(model_self, mixture, value):
                return value

            def ispec(model_self, value, length=None, scale=0):
                owner.frequency = value
                return value.new_zeros(value.shape[0], value.shape[1], 2, length)

            model._spec = types.MethodType(spec, model)
            model._magnitude = types.MethodType(magnitude, model)
            model._mask = types.MethodType(mask, model)
            model._ispec = types.MethodType(ispec, model)

        def forward(self, waveform, spectrum):
            self.spectrum = spectrum
            time_branch = self.model(waveform)
            return self.frequency, time_branch

    core = Core(copy.deepcopy(original)).eval()
    waveform = torch.randn(1, 2, samples) * 0.05
    args.output.parent.mkdir(parents=True, exist_ok=True)

    with torch.inference_mode():
        z = original._spec(waveform)
        spectrum = original._magnitude(z)
        reference = original(waveform)
        frequency, time_branch = core(waveform, spectrum)
        recombined = original._ispec(original._mask(z, frequency), samples) + time_branch
        split_error = float((reference - recombined).abs().max())
        print(f"split max abs error: {split_error:.8g}", flush=True)
        if split_error > 1e-5:
            raise RuntimeError("Split graph differs from the original model")

        if not args.verify_only:
            started = time.perf_counter()
            torch.onnx.export(
                core, (waveform, spectrum), str(args.output),
                input_names=["waveform", "spectrum"],
                output_names=["frequency", "time"],
                opset_version=17, export_params=True,
                do_constant_folding=True, dynamo=False,
            )
            print(f"export seconds: {time.perf_counter() - started:.3f}", flush=True)
            onnx.checker.check_model(str(args.output))

        options = ort.SessionOptions()
        options.intra_op_num_threads = args.threads
        session = ort.InferenceSession(str(args.output), options, providers=["CPUExecutionProvider"])
        onnx_frequency, onnx_time = session.run(None, {
            "waveform": waveform.numpy(), "spectrum": spectrum.numpy(),
        })
        actual = original._ispec(
            original._mask(z, torch.from_numpy(onnx_frequency)), samples,
        ) + torch.from_numpy(onnx_time)
        wave_error = float((reference - actual).abs().max())
        wave_rmse = float((reference - actual).square().mean().sqrt())
        if not np.isfinite(onnx_frequency).all() or not np.isfinite(onnx_time).all():
            raise RuntimeError("ONNX produced non-finite values")
        if wave_error > 1e-3:
            raise RuntimeError(f"ONNX waveform parity failed: {wave_error}")
        manifest = {
            "model": "htdemucs", "sources": list(original.sources),
            "sampleRate": original.samplerate, "contextFrames": samples,
            "nfft": original.nfft, "hopLength": original.hop_length,
            "inputShapes": {x.name: x.shape for x in session.get_inputs()},
            "outputShapes": {x.name: x.shape for x in session.get_outputs()},
            "opset": 17, "splitMaxAbsError": split_error,
            "onnxWaveformMaxAbsError": wave_error, "onnxWaveformRmse": wave_rmse,
            "onnxRuntime": ort.__version__, "torch": torch.__version__,
            "onnx": onnx.__version__, "providers": session.get_providers(),
            "onnxSha256": sha256(args.output),
            "codeLicense": "MIT", "weightsLicense": "UnclearResearchPurpose",
            "weightsNotice": "https://github.com/facebookresearch/demucs/issues/508#issuecomment-1663033356",
        }
        if args.checkpoint:
            manifest["checkpointSha256"] = sha256(args.checkpoint)
        args.output.with_suffix(".json").write_text(
            json.dumps(manifest, indent=2) + "\n", encoding="utf-8",
        )
        np.savez(args.output.with_suffix(".parity.npz"),
                 waveform=waveform.numpy(), spectrum=spectrum.numpy(),
                 frequency=onnx_frequency, time=onnx_time, reference=reference.numpy())
        print(json.dumps(manifest, indent=2), flush=True)


if __name__ == "__main__":
    main()
