#!/usr/bin/env python3
"""Generate tiny opset-13 ONNX fixture models for ml.onnx_runtime tests and demo help patch."""
from pathlib import Path
import shutil

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper


def build_gain_half(out_path: Path) -> None:
    x = helper.make_tensor_value_info("x", TensorProto.FLOAT, [1, 1, "N"])
    y = helper.make_tensor_value_info("y", TensorProto.FLOAT, [1, 1, "N"])
    half = numpy_helper.from_array(np.array([0.5], dtype=np.float32), name="half")
    node = helper.make_node("Mul", inputs=["x", "half"], outputs=["y"], name="mul_half")
    graph = helper.make_graph([node], "gain_half_graph", [x], [y], initializer=[half])
    model = helper.make_model(graph, producer_name="plugit", opset_imports=[helper.make_opsetid("", 13)])
    model.ir_version = 7
    onnx.checker.check_model(model)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    onnx.save(model, str(out_path))


def build_frame_mean(out_path: Path) -> None:
    x = helper.make_tensor_value_info("x", TensorProto.FLOAT, [1, 1, "N"])
    y = helper.make_tensor_value_info("y", TensorProto.FLOAT, [1, 1])
    node = helper.make_node("ReduceMean", inputs=["x"], outputs=["y"], name="reduce_mean", axes=[-1], keepdims=0)
    graph = helper.make_graph([node], "frame_mean_graph", [x], [y])
    model = helper.make_model(graph, producer_name="plugit", opset_imports=[helper.make_opsetid("", 13)])
    model.ir_version = 7
    onnx.checker.check_model(model)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    onnx.save(model, str(out_path))


def main() -> None:
    repo = Path(__file__).resolve().parents[2]
    fx_dir = repo / "tests" / "fixtures" / "onnx"
    demo_path = repo / "assets" / "onnx" / "gain_half_demo.onnx"

    gain_path = fx_dir / "gain_half.onnx"
    mean_path = fx_dir / "frame_mean.onnx"

    build_gain_half(gain_path)
    build_frame_mean(mean_path)

    demo_path.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(gain_path, demo_path)

    for p in (gain_path, mean_path, demo_path):
        print(f"Wrote {p} ({p.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
