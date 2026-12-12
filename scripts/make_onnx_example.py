#!/usr/bin/env python3
"""Writes examples/tiny_cnn.onnx: a small MNIST-shaped CNN with a residual skip connection and random weights.

    pip install onnx numpy && python scripts/make_onnx_example.py
"""
import pathlib
import numpy as np
from onnx import TensorProto, helper, numpy_helper, save

rng = np.random.default_rng(7)
def w(name, *shape, scale=0.25):
    return numpy_helper.from_array((rng.standard_normal(shape) * scale).astype("float32"), name)
def b(name, n):
    return numpy_helper.from_array(np.zeros(n, "float32"), name)

inits = [w("c1_w", 8, 1, 3, 3), b("c1_b", 8),
         w("ca_w", 8, 8, 3, 3, scale=0.15), b("ca_b", 8),
         w("cb_w", 8, 8, 3, 3, scale=0.15), b("cb_b", 8),
         w("cs_w", 8, 8, 1, 1, scale=0.3), b("cs_b", 8),
         w("fc_w", 8, 10, scale=0.4), b("fc_b", 10)]
conv = lambda i, wn, bn, o, pad: helper.make_node("Conv", [i, wn, bn], [o], pads=[pad] * 4)
nodes = [
    conv("image", "c1_w", "c1_b", "c1", 1),
    helper.make_node("Relu", ["c1"], ["r1"]),
    helper.make_node("MaxPool", ["r1"], ["p1"], kernel_shape=[2, 2], strides=[2, 2]),
    conv("p1", "ca_w", "ca_b", "ca", 1),                    # residual branch
    helper.make_node("Relu", ["ca"], ["ra"]),
    conv("ra", "cb_w", "cb_b", "cb", 1),
    conv("p1", "cs_w", "cs_b", "cs", 0),                    # skip connection (1x1)
    helper.make_node("Add", ["cb", "cs"], ["sum"]),
    helper.make_node("Relu", ["sum"], ["r2"]),
    helper.make_node("GlobalAveragePool", ["r2"], ["gap"]),
    helper.make_node("Flatten", ["gap"], ["flat"]),
    helper.make_node("Gemm", ["flat", "fc_w", "fc_b"], ["logits"]),
    helper.make_node("Softmax", ["logits"], ["probs"], axis=1),
]
graph = helper.make_graph(nodes, "tiny_resnet", [helper.make_tensor_value_info("image", TensorProto.FLOAT, [1, 1, 28, 28])],
                          [helper.make_tensor_value_info("probs", TensorProto.FLOAT, [1, 10])], inits)
model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 13)], producer_name="loom-examples")
out = pathlib.Path(__file__).resolve().parent.parent / "examples" / "tiny_cnn.onnx"
save(model, out)
print("wrote", out, out.stat().st_size, "bytes")
