# P5 benchmark (throwaway): one (EP, model) pair per process, so startup and
# VRAM are measured cleanly. Prints one JSON line. See README.md.
#   python bench.py cuda|dml|winml-dml|trtrtx model.onnx [trt_rtx_cache_dir]
#   Set P5_NO_CPU_FALLBACK=1 to fail instead of silently running nodes on the CPU.
import json, os, subprocess, sys, time
import numpy as np

ep, model = sys.argv[1], sys.argv[2]
cache = sys.argv[3] if len(sys.argv) > 3 else None
runs = 300

def gpu_mem_mb():
    out = subprocess.run(["nvidia-smi", "--query-gpu=memory.used", "--format=csv,noheader,nounits"],
                         capture_output=True, text=True).stdout
    return float(out.strip().splitlines()[0])

t_import = time.perf_counter()
import onnxruntime as ort
ort.set_default_logger_severity(3)
so = ort.SessionOptions()
so.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
if os.environ.get("P5_NO_CPU_FALLBACK") == "1":
    so.add_session_config_entry("session.disable_cpu_ep_fallback", "1")
mem0 = gpu_mem_mb()
t0 = time.perf_counter()

if ep == "cuda":
    if hasattr(ort, "preload_dlls"): ort.preload_dlls()
    sess = ort.InferenceSession(model, so, providers=[("CUDAExecutionProvider", {}), "CPUExecutionProvider"])
elif ep == "dml":
    so.enable_mem_pattern = False
    so.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
    sess = ort.InferenceSession(model, so, providers=["DmlExecutionProvider", "CPUExecutionProvider"])
elif ep in ("trtrtx", "winml-dml"):
    from winui3.microsoft.windows.applicationmodel.dynamicdependency.bootstrap import initialize
    import winui3.microsoft.windows.ai.machinelearning as winml
    _boot = initialize(); _boot.__enter__()
    t0 = time.perf_counter()
    cat = winml.ExecutionProviderCatalog.get_default()
    name = "NvTensorRTRTXExecutionProvider" if ep == "trtrtx" else "DmlExecutionProvider"
    if ep == "trtrtx":
        p = next(p for p in cat.find_all_providers() if p.name == name)
        p.ensure_ready_async().get()
        ort.register_execution_provider_library(name, p.library_path)
    devs = [d for d in ort.get_ep_devices() if d.ep_name == name][:1]
    opts = {}
    if ep == "trtrtx" and cache:
        os.makedirs(cache, exist_ok=True)
        opts["nv_runtime_cache_path"] = cache
    so.add_provider_for_devices(devs, opts)
    sess = ort.InferenceSession(model, so)
else:
    sys.exit("unknown ep " + ep)
t_create = time.perf_counter() - t0

feeds = {}
rng = np.random.default_rng(0)
for i in sess.get_inputs():
    shape = [d if isinstance(d, int) else 1 for d in i.shape]
    dt = np.float16 if "float16" in i.type else np.float32
    feeds[i.name] = rng.random(shape, dtype=np.float32).astype(dt)

t1 = time.perf_counter(); sess.run(None, feeds); t_first = time.perf_counter() - t1
for _ in range(20): sess.run(None, feeds)
lat = []
for _ in range(runs):
    a = time.perf_counter(); sess.run(None, feeds); lat.append((time.perf_counter() - a) * 1000)
lat.sort()
mem1 = gpu_mem_mb()
print(json.dumps({"ep": ep, "model": os.path.basename(model), "providers": sess.get_providers()[:1],
                  "create_s": round(t_create, 3), "first_run_ms": round(t_first * 1000, 2),
                  "p50_ms": round(lat[len(lat)//2], 3), "p99_ms": round(lat[int(len(lat)*0.99)], 3),
                  "vram_mb": round(mem1 - mem0), "inputs": {i.name: i.shape for i in sess.get_inputs()}}))
