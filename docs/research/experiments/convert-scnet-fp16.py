"""Prepare SCNet FP16 neural-core experiments; perform no runtime inference."""

from __future__ import annotations

import argparse
from collections import Counter
import hashlib
import importlib.metadata
import json
from pathlib import Path
import time

import onnx
from onnxconverter_common import float16


def digest(path: Path) -> str:
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def io_description(values: object) -> dict[str, object]:
    result = {}
    for value in values:
        tensor = value.type.tensor_type
        result[value.name] = {
            "type": onnx.TensorProto.DataType.Name(tensor.elem_type),
            "shape": [dimension.dim_value if dimension.HasField("dim_value") else dimension.dim_param
                      for dimension in tensor.shape.dim],
        }
    return result


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, nargs="+", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--keep-fp32-ops", nargs="*", default=[])
    parser.add_argument("--suffix", default="fp16")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    blocked = sorted(set(float16.DEFAULT_OP_BLOCK_LIST) | set(args.keep_fp32_ops))
    for path in args.input:
        begin = time.perf_counter()
        source_hash = digest(path)
        source = onnx.load(str(path))
        metadata = {value.key: value.value for value in source.metadata_props}
        if metadata.get("model_family") != "scnet":
            parser.error(f"Expected model_family=scnet metadata: {path}")
        converted = float16.convert_float_to_float16(
            source, keep_io_types=True, op_block_list=blocked,
            min_positive_val=1e-7, max_finite_val=1e4)
        metadata.update({
            "model_precision": "float16_core_float32_io", "io_precision": "float32",
            "source_fp32_onnx_sha256": source_hash,
            "fp16_conversion_tool": "onnxconverter-common " + importlib.metadata.version("onnxconverter-common"),
        })
        onnx.helper.set_model_props(converted, metadata)
        converted = onnx.shape_inference.infer_shapes(converted, check_type=True, strict_mode=True)
        onnx.checker.check_model(converted, full_check=True)
        if any(value.type.tensor_type.elem_type != onnx.TensorProto.FLOAT
               for value in list(converted.graph.input) + list(converted.graph.output)):
            raise RuntimeError("keep_io_types=True did not preserve float32 graph I/O")
        destination = args.output / f"{path.stem}-{args.suffix}.onnx"
        temporary = destination.with_suffix(".tmp.onnx")
        onnx.save_model(converted, str(temporary))
        temporary.replace(destination)
        report = {
            "model": "SCNet standard", "inputModel": str(path.resolve()),
            "inputSha256": source_hash, "outputModel": str(destination.resolve()),
            "onnxSha256": digest(destination), "onnxBytes": destination.stat().st_size,
            "keepIoTypes": True, "inputs": io_description(converted.graph.input),
            "outputs": io_description(converted.graph.output), "customMetadata": metadata,
            "fp32BlockedOpTypes": blocked, "minPositiveValue": 1e-7, "maxFiniteValue": 1e4,
            "initializerTypes": dict(Counter(onnx.TensorProto.DataType.Name(value.data_type)
                                            for value in converted.graph.initializer)),
            "opTypes": dict(Counter(value.op_type for value in converted.graph.node)),
            "versions": {name: importlib.metadata.version(name) for name in ("onnx", "onnxconverter-common")},
            "conversionSeconds": time.perf_counter() - begin,
            "validation": "strict type/shape inference and full ONNX checker only; no CPU/GPU runtime execution",
            "note": "Experimental FP16 neural core. External STFT, mean/std and iSTFT remain FP32. Not the default backend; CPU runtime compatibility is not claimed.",
        }
        destination.with_suffix(".json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        print(json.dumps({"model": str(destination), "bytes": report["onnxBytes"],
                          "inputs": report["inputs"], "outputs": report["outputs"],
                          "initializerTypes": report["initializerTypes"]}), flush=True)


if __name__ == "__main__":
    main()
