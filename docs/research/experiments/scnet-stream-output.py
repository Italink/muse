"""Export a static tail-output graph without changing the SCNet core."""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path

import onnx
from onnx import TensorProto, helper


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--tail-frames", type=int, default=20)
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Choose a new output file")
    model = onnx.load(args.model, load_external_data=False)
    if len(model.graph.output) != 1 or model.graph.output[0].name != "stems_spec":
        raise ValueError("Expected one full SCNet spectrum output")
    output = model.graph.output[0]
    shape = [dim.dim_value for dim in output.type.tensor_type.shape.dim]
    if shape[:4] != [1, 4, 4, 2049] or not 0 < args.tail_frames < shape[-1]:
        raise ValueError("Unexpected SCNet output shape or tail length")
    full_name = "stems_spec_full_history"
    for node in model.graph.node:
        for index, name in enumerate(node.output):
            if name == output.name:
                node.output[index] = full_name
        for index, name in enumerate(node.input):
            if name == output.name:
                node.input[index] = full_name
    for value in model.graph.value_info:
        if value.name == output.name:
            value.name = full_name
    offset = shape[-1] - args.tail_frames
    values = {"starts": offset, "ends": shape[-1], "axes": 4, "steps": 1}
    inputs = [full_name]
    for name, value in values.items():
        tensor_name = "stream_output_" + name
        model.graph.initializer.append(helper.make_tensor(tensor_name, TensorProto.INT64, [1], [value]))
        inputs.append(tensor_name)
    model.graph.node.append(helper.make_node("Slice", inputs, [output.name], name="StreamOutputTail"))
    output.type.tensor_type.shape.dim[-1].dim_value = args.tail_frames
    metadata = {item.key: item.value for item in model.metadata_props}
    metadata.update(output_frame_offset=str(offset), output_frames=str(args.tail_frames),
                    native_range_only="true", source_full_graph_sha256=hashlib.sha256(args.model.read_bytes()).hexdigest())
    helper.set_model_props(model, metadata)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    for tensor in model.graph.initializer:
        if tensor.data_location == TensorProto.EXTERNAL:
            location = next(item.value for item in tensor.external_data if item.key == "location")
            if not (args.output.parent / location).is_file():
                raise FileNotFoundError(f"Copy the shared weights beside the output first: {location}")
    onnx.save(model, args.output)
    onnx.checker.check_model(str(args.output))
    print(f"Tail output: {shape[-1]} -> {args.tail_frames} frames; offset={offset}; "
          f"bytes={4 * 4 * 2049 * args.tail_frames * 4}")


if __name__ == "__main__":
    main()
