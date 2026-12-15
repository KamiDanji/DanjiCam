# Compares a converted ONNX model with its TFLite original on random input.
#   python verify_conversion.py a.tflite a.onnx [b.tflite b.onnx ...]
import sys, numpy as np, tensorflow as tf, onnxruntime as ort
pairs = sys.argv[1:]
for i in range(0, len(pairs), 2):
    tfl, onx = pairs[i], pairs[i+1]
    it = tf.lite.Interpreter(model_path=tfl); it.allocate_tensors()
    ins = it.get_input_details()
    rng = np.random.default_rng(0)
    feeds = []
    for d in ins:
        x = rng.random(d["shape"], dtype=np.float32).astype(d["dtype"]); it.set_tensor(d["index"], x); feeds.append(x)
    it.invoke()
    ref = [it.get_tensor(o["index"]) for o in it.get_output_details()]
    s = ort.InferenceSession(onx, providers=["CPUExecutionProvider"])
    out = s.run(None, {inp.name: f for inp, f in zip(s.get_inputs(), feeds)})
    errs = []
    for r in ref:
        m = [o for o in out if o.shape == r.shape]
        errs.append(min(float(np.max(np.abs(o - r))) for o in m) if m else float("nan"))
    print(f"{onx.split('/')[-1]:34} in={[tuple(d['shape']) for d in ins]} outs={len(ref)} max_abs_err={max(errs):.2e}")
