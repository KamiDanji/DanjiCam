# Replaces a TFLite model's DENSIFY ops (sparse constant weights) with their dense
# results, so tf2onnx can convert it (it crashes on DENSIFY). The dense values come
# from the TFLite interpreter itself, so the rewritten model computes the same thing.
#   python densify_tflite.py in.tflite out.tflite
import sys

import numpy as np
import tensorflow as tf
from tensorflow.lite.python import schema_py_generated as schema
from tensorflow.lite.tools import flatbuffer_utils


def main(src: str, dst: str) -> None:
    model = flatbuffer_utils.read_model(src)
    it = tf.lite.Interpreter(model_path=src, experimental_preserve_all_tensors=True)
    it.allocate_tensors()
    for d in it.get_input_details():
        it.set_tensor(d["index"], np.zeros(d["shape"], d["dtype"]))
    it.invoke()

    densify = [i for i, c in enumerate(model.operatorCodes)
               if max(c.builtinCode, c.deprecatedBuiltinCode) == schema.BuiltinOperator.DENSIFY]
    graph = model.subgraphs[0]
    kept, replaced, sparse_inputs = [], 0, []
    for op in graph.operators:
        if op.opcodeIndex not in densify:
            kept.append(op)
            continue
        t_index = op.outputs[0]
        dense = it.get_tensor(t_index)
        tensor = graph.tensors[t_index]
        buf = schema.BufferT()
        buf.data = np.frombuffer(dense.tobytes(), dtype=np.uint8)
        model.buffers.append(buf)
        tensor.buffer = len(model.buffers) - 1
        sparse_inputs.append(op.inputs[0])
        replaced += 1
    graph.operators = kept
    # The sparse inputs are unused now. Their compressed buffers do not match their
    # shapes and their sparsity metadata crashes tf2onnx, so both are detached.
    for t_index in sparse_inputs:
        graph.tensors[t_index].sparsity = None
        graph.tensors[t_index].buffer = 0  # buffer 0 is the empty sentinel
    flatbuffer_utils.write_model(model, dst)
    print(f"{src}: {replaced} DENSIFY ops replaced by constants")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
