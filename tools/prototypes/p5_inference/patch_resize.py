# Rewrites tf2onnx's `tf_half_pixel_for_nn` nearest Resize nodes to `asymmetric`.
# TensorRT(-RTX) rejects the TF mode. For integer scales (checked) both modes
# pick the same source pixel: floor((x + 0.5) / s) == floor(x / s) for s = 2.
#   python patch_resize.py in.onnx out.onnx
import sys
import onnx
from onnx import numpy_helper

model = onnx.load(sys.argv[1])
inits = {i.name: numpy_helper.to_array(i) for i in model.graph.initializer}
for node in model.graph.node:
    if node.op_type != "Resize":
        continue
    for attr in node.attribute:
        if attr.name == "coordinate_transformation_mode" and attr.s == b"tf_half_pixel_for_nn":
            scales = inits.get(node.input[2]) if len(node.input) > 2 else None
            if scales is None or any(abs(s - round(s)) > 1e-6 or s < 1 for s in scales):
                sys.exit(f"{node.name}: non-integer or unknown scales {scales}; not equivalent")
            attr.s = b"asymmetric"
            print(f"{node.name}: tf_half_pixel_for_nn -> asymmetric (scales {scales.tolist()})")
onnx.save(model, sys.argv[2])
