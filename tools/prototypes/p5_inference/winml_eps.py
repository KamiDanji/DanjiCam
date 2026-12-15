# Lists Windows ML catalog execution providers; --ensure downloads and registers them.
import sys, time
import onnxruntime as ort
from winui3.microsoft.windows.applicationmodel.dynamicdependency.bootstrap import initialize, InitializeOptions
import winui3.microsoft.windows.ai.machinelearning as winml

with initialize(options=InitializeOptions.NONE):
    catalog = winml.ExecutionProviderCatalog.get_default()
    for p in catalog.find_all_providers():
        print(f"EP {p.name}: state={p.ready_state} cert={p.certification} path={p.library_path!r}")
    if "--ensure" in sys.argv:
        for p in catalog.find_all_providers():
            t0 = time.perf_counter()
            r = p.ensure_ready_async().get()
            print(f"ensure {p.name}: status={r.status} {time.perf_counter()-t0:.1f}s path={p.library_path!r}")
            if p.library_path:
                try:
                    ort.register_execution_provider_library(p.name, p.library_path)
                except Exception as e:
                    print("  register failed:", e)
    print("ORT", ort.__version__, [d.ep_name for d in ort.get_ep_devices()] if hasattr(ort, "get_ep_devices") else ort.get_available_providers())
