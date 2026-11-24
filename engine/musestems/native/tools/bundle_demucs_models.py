"""Deduplicate ONNX initializers into a shared native-runtime data file."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil

import numpy as np
import onnx
from onnx import external_data_helper, numpy_helper


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        while block := source.read(1024 * 1024):
            digest.update(block)
    return digest.hexdigest()


def provenance(source):
    visited = set()
    current = source.resolve()
    chain = []
    for _ in range(8):
        if current in visited:
            raise ValueError("Cyclic model provenance")
        visited.add(current)
        sidecar = current.with_suffix(".json")
        if not sidecar.exists():
            return {}, current, chain
        manifest = json.loads(sidecar.read_text(encoding="utf-8"))
        if manifest.get("onnxSha256") and manifest["onnxSha256"] != sha256(current):
            raise ValueError(f"Model manifest hash differs from {current}")
        parent = manifest.get("inputModel")
        if not parent:
            return manifest, current, chain
        parent = Path(parent)
        if not parent.is_absolute():
            parent = current.parent / parent
        if not manifest.get("inputSha256") or sha256(parent) != manifest["inputSha256"]:
            raise ValueError(f"Derived model provenance hash differs from {parent}")
        chain.append({"model": str(parent), "sha256": manifest["inputSha256"]})
        current = parent.resolve()
    raise ValueError("Model provenance chain exceeds the supported depth")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--model", type=Path, action="append", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--verify", action="store_true")
    parser.add_argument("--threads", type=int, default=4)
    parser.add_argument("--family", choices=["htdemucs", "scnet"])
    args = parser.parse_args()
    names = [x.name.casefold() for x in args.model]
    if len(names) != len(set(names)):
        raise ValueError("Model filenames must be unique within the bundle")
    args.output.mkdir(parents=True, exist_ok=True)
    first_model = onnx.load(str(args.model[0]), load_external_data=False)
    first_metadata = {x.key: x.value for x in first_model.metadata_props}
    family = args.family or first_metadata.get("model_family", "htdemucs")
    if family not in ("htdemucs", "scnet"):
        raise ValueError(f"Unsupported model family: {family}")
    precision = first_metadata.get("model_precision", "float32")
    blob_name = f"{family}-fp16.weights.bin" if precision == "float16_core_float32_io" \
        else f"{family}.weights.bin"
    blob_path = args.output / blob_name
    temporary = blob_path.with_suffix(".bin.part")
    tensors = {}
    models = []
    referenced_bytes = 0
    with temporary.open("wb") as target:
        for source in args.model:
            model = onnx.load(str(source))
            metadata = {x.key: x.value for x in model.metadata_props}
            detected_family = metadata.get("model_family", "htdemucs")
            if detected_family != family:
                raise ValueError("A shared weights bundle must contain one model family")
            if metadata.get("model_precision", "float32") != precision:
                raise ValueError("A shared weights bundle must contain one model precision")
            external_count = 0
            for tensor in model.graph.initializer:
                array = numpy_helper.to_array(tensor)
                if array.dtype.hasobject or array.nbytes < 4096:
                    continue
                data = array.tobytes(order="C")
                key = hashlib.sha256(data).hexdigest()
                referenced_bytes += len(data)
                entry = tensors.get(key)
                if entry is None:
                    alignment = (-target.tell()) % 4096
                    target.write(b"\0" * alignment)
                    entry = {"offset": target.tell(), "length": len(data)}
                    target.write(data)
                    tensors[key] = entry
                tensor.raw_data = data
                external_data_helper.set_external_data(
                    tensor, location=blob_name, offset=entry["offset"], length=entry["length"],
                )
                for field in ("raw_data", "float_data", "int32_data", "string_data",
                              "int64_data", "double_data", "uint64_data"):
                    tensor.ClearField(field)
                external_count += 1
            destination = args.output / source.name
            onnx.save_model(model, str(destination))
            models.append({
                "file": destination.name, "source": str(source),
                "sourceSha256": sha256(source), "sha256": sha256(destination),
                "graphBytes": destination.stat().st_size,
                "externalTensorCount": external_count,
                "contextFrames": int(metadata["context_frames"]) if family == "scnet"
                    else model.graph.input[0].type.tensor_type.shape.dim[2].dim_value,
                "customMetadata": metadata,
                "inputTypes": {x.name: onnx.TensorProto.DataType.Name(x.type.tensor_type.elem_type)
                               for x in model.graph.input},
                "outputTypes": {x.name: onnx.TensorProto.DataType.Name(x.type.tensor_type.elem_type)
                                for x in model.graph.output},
            })
            source_manifest, parity_source, chain = provenance(source)
            models[-1]["provenanceChain"] = chain
            models[-1]["parityInputSource"] = str(parity_source)
            if source_manifest:
                if "checkpointSha256" in source_manifest:
                    models[-1]["checkpointSha256"] = source_manifest["checkpointSha256"]
                if family == "scnet":
                    if source_manifest.get("weightsLicense") != "MIT" or not source_manifest.get("weightsLicenseConfirmation"):
                        raise ValueError("SCNet bundle requires explicit MIT weight provenance in each source manifest")
                    models[-1]["weightsLicenseConfirmation"] = source_manifest["weightsLicenseConfirmation"]
            elif family == "scnet":
                raise ValueError("SCNet bundle requires a source manifest with weight provenance")
            print(f"{source.name}: graph {destination.stat().st_size} bytes, "
                  f"{external_count} shared initializers", flush=True)
    temporary.replace(blob_path)

    for source, entry in zip(args.model, models):
        destination = args.output / entry["file"]
        onnx.checker.check_model(str(destination))
        if args.verify:
            import onnxruntime as ort
            parity_source = Path(entry["parityInputSource"])
            parity_path = parity_source.with_name(parity_source.stem + "-music.parity.npz") if family == "scnet" \
                else source.with_suffix(".parity.npz")
            options = ort.SessionOptions()
            options.intra_op_num_threads = args.threads
            session = ort.InferenceSession(str(destination), options,
                                          providers=["CPUExecutionProvider"])
            reference_session = ort.InferenceSession(str(source), options,
                                                    providers=["CPUExecutionProvider"])
            with np.load(parity_path) as data:
                if family == "scnet":
                    feed = {"mix_spec": data["inputSpectrum"]}
                    frequency, = session.run(None, feed)
                    reference_frequency, = reference_session.run(None, feed)
                    if not np.isfinite(frequency).all():
                        raise RuntimeError("Shared SCNet graph produced non-finite values")
                    errors = {"frequencyMaxAbs": float(np.max(np.abs(frequency - reference_frequency)))}
                else:
                    feed = {
                        "waveform": data["waveform"], "spectrum": data["spectrum"],
                    }
                    frequency, time = session.run(None, feed)
                    reference_frequency, reference_time = reference_session.run(None, feed)
                    if not np.isfinite(frequency).all() or not np.isfinite(time).all():
                        raise RuntimeError("Shared HT-Demucs graph produced non-finite values")
                    errors = {
                        "frequencyMaxAbs": float(np.max(np.abs(frequency - reference_frequency))),
                        "timeMaxAbs": float(np.max(np.abs(time - reference_time))),
                    }
            if max(errors.values()) > 1e-5:
                raise RuntimeError(f"Shared-weights parity failed for {source}: {errors}")
            entry["cpuGraphParity"] = errors
            entry["cpuGraphParityReference"] = "source ONNX with CPUExecutionProvider"
            print(f"{source.name}: {errors}", flush=True)

    manifest = {
        "format": 1, "model": family, "precision": precision, "sampleRate": 44100,
        "sources": ["drums", "bass", "other", "vocals"],
        "weightsFile": blob_name, "weightsSha256": sha256(blob_path),
        "weightsBytes": blob_path.stat().st_size, "uniqueExternalTensors": len(tensors),
        "referencedTensorBytes": referenced_bytes, "models": models,
        "totalBytes": blob_path.stat().st_size + sum(x["graphBytes"] for x in models),
        "originalModelBytes": sum(x.stat().st_size for x in args.model),
        "codeLicense": "MIT",
    }
    license_directory = Path(__file__).resolve().parent.parent / "licenses"
    if family == "scnet":
        documents = ["SCNet-LICENSE.txt", "SCNet-WEIGHTS-LICENSE-EVIDENCE.md",
                     "SCNet-WEIGHTS-LICENSE-SNAPSHOT.jsonl", "demixr-export-LICENSE"]
        manifest.update(codeLicenseFile=documents[0], weightsLicense="MIT",
                        weightsLicenseConfirmation=models[0]["weightsLicenseConfirmation"],
                        attributionFiles=documents)
        for document in documents:
            shutil.copy2(license_directory / document, args.output / document)
    else:
        manifest.update(codeLicenseFile="DEMUCS-LICENSE", weightsLicense="UnclearResearchPurpose",
                        weightsNoticeFile="WEIGHTS-NOTICE.md")
        shutil.copy2(license_directory / "DEMUCS-LICENSE", args.output / manifest["codeLicenseFile"])
        shutil.copy2(license_directory / "DEMUCS-WEIGHTS-NOTICE.md",
                     args.output / manifest["weightsNoticeFile"])
    (args.output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n",
                                               encoding="utf-8")
    print(json.dumps(manifest, indent=2), flush=True)


if __name__ == "__main__":
    main()
