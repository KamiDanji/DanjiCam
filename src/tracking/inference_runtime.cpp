// Danji Cam — inference backend adapter (ADR-0006). Production version of the P5b prototype.
#include "inference_runtime.h"

#include "preprocess.h"

#include <danji/core/log.h>

#include <DirectML.h>
#include <WinMLEpCatalog.h>
#include <d3d12.h>
#include <dml_provider_factory.h>
#include <dxgi1_6.h>
#include <onnxruntime_cxx_api.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>

using Microsoft::WRL::ComPtr;

namespace danji::tracking::detail {

namespace {

// ---- Minimal CUDA driver API: nvcuda.dll ships with the NVIDIA driver, no toolkit (P5b) ----
namespace cu {
using CuResult = int;
using Device = int;
using Context = struct CUctx_st*;
using Stream = struct CUstream_st*;
using DevicePtr = unsigned long long;
using ExtMemory = struct CUextMemory_st*;
using ExtSemaphore = struct CUextSemaphore_st*;
using Array = struct CUarray_st*;
using MipmappedArray = struct CUmipmappedArray_st*;
constexpr int      kExtMemD3D11Resource = 6;
constexpr unsigned kExtMemDedicated = 1;
constexpr int      kExtSemD3D12Fence = 4;
constexpr int      kFormatFloat = 0x20;
constexpr int      kMemoryTypeDevice = 2;
constexpr int      kMemoryTypeArray = 3;
struct Win32Handle {
    void*       handle;
    const void* name;
};
struct ExtMemHandleDesc {
    int type;
    union {
        int         fd;
        Win32Handle win32;
        const void* nvSciBufObject;
    } handle;
    unsigned long long size;
    unsigned int       flags;
    unsigned int       reserved[16];
};
struct ExtSemHandleDesc {
    int type;
    union {
        int         fd;
        Win32Handle win32;
        const void* nvSciSyncObj;
    } handle;
    unsigned int flags;
    unsigned int reserved[16];
};
struct ExtSemWaitParams {
    struct {
        struct {
            unsigned long long value;
        } fence;
        union {
            void*              fence;
            unsigned long long reserved;
        } nvSciSync;
        struct {
            unsigned long long key;
            unsigned int       timeoutMs;
        } keyedMutex;
        unsigned int reserved[10];
    } params;
    unsigned int flags;
    unsigned int reserved[16];
};
struct ExtSemSignalParams {
    struct {
        struct {
            unsigned long long value;
        } fence;
        union {
            void*              fence;
            unsigned long long reserved;
        } nvSciSync;
        struct {
            unsigned long long key;
        } keyedMutex;
        unsigned int reserved[12];
    } params;
    unsigned int flags;
    unsigned int reserved[16];
};
struct Array3DDesc {
    std::size_t  Width, Height, Depth;
    int          Format;
    unsigned int NumChannels, Flags;
};
struct ExtMemMipmappedArrayDesc {
    unsigned long long offset;
    Array3DDesc        arrayDesc;
    unsigned int       numLevels;
    unsigned int       reserved[16];
};
struct Memcpy2D {
    std::size_t srcXInBytes, srcY;
    int         srcMemoryType;
    const void* srcHost;
    DevicePtr   srcDevice;
    Array       srcArray;
    std::size_t srcPitch;
    std::size_t dstXInBytes, dstY;
    int         dstMemoryType;
    void*       dstHost;
    DevicePtr   dstDevice;
    Array       dstArray;
    std::size_t dstPitch;
    std::size_t WidthInBytes, Height;
};
struct Api {
    CuResult (*init)(unsigned) = nullptr;
    CuResult (*deviceGetCount)(int*) = nullptr;
    CuResult (*deviceGet)(Device*, int) = nullptr;
    CuResult (*deviceGetLuid)(char*, unsigned*, Device) = nullptr;
    CuResult (*primaryCtxRetain)(Context*, Device) = nullptr;
    CuResult (*primaryCtxRelease)(Device) = nullptr;
    CuResult (*ctxSetCurrent)(Context) = nullptr;
    CuResult (*streamCreate)(Stream*, unsigned) = nullptr;
    CuResult (*streamDestroy)(Stream) = nullptr;
    CuResult (*streamSynchronize)(Stream) = nullptr;
    CuResult (*importExternalMemory)(ExtMemory*, const ExtMemHandleDesc*) = nullptr;
    CuResult (*destroyExternalMemory)(ExtMemory) = nullptr;
    CuResult (*importExternalSemaphore)(ExtSemaphore*, const ExtSemHandleDesc*) = nullptr;
    CuResult (*destroyExternalSemaphore)(ExtSemaphore) = nullptr;
    CuResult (*waitExternalSemaphoresAsync)(const ExtSemaphore*, const ExtSemWaitParams*, unsigned, Stream) = nullptr;
    CuResult (*signalExternalSemaphoresAsync)(const ExtSemaphore*, const ExtSemSignalParams*, unsigned, Stream) = nullptr;
    CuResult (*getMappedMipmappedArray)(MipmappedArray*, ExtMemory, const ExtMemMipmappedArrayDesc*) = nullptr;
    CuResult (*mipmappedArrayGetLevel)(Array*, MipmappedArray, unsigned) = nullptr;
    CuResult (*memAlloc)(DevicePtr*, std::size_t) = nullptr;
    CuResult (*memFree)(DevicePtr) = nullptr;
    CuResult (*memcpy2DAsync)(const Memcpy2D*, Stream) = nullptr;
};

template <class F>
bool load(HMODULE m, F& f, const char* name) {
    f = reinterpret_cast<F>(reinterpret_cast<void*>(::GetProcAddress(m, name)));
    return f != nullptr;
}

bool loadApi(Api& a) {
    HMODULE m = ::LoadLibraryExW(L"nvcuda.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (m == nullptr) return false;
    return load(m, a.init, "cuInit") && load(m, a.deviceGetCount, "cuDeviceGetCount") &&
           load(m, a.deviceGet, "cuDeviceGet") && load(m, a.deviceGetLuid, "cuDeviceGetLuid") &&
           load(m, a.primaryCtxRetain, "cuDevicePrimaryCtxRetain") &&
           load(m, a.primaryCtxRelease, "cuDevicePrimaryCtxRelease_v2") &&
           load(m, a.ctxSetCurrent, "cuCtxSetCurrent") && load(m, a.streamCreate, "cuStreamCreate") &&
           load(m, a.streamDestroy, "cuStreamDestroy_v2") && load(m, a.streamSynchronize, "cuStreamSynchronize") &&
           load(m, a.importExternalMemory, "cuImportExternalMemory") &&
           load(m, a.destroyExternalMemory, "cuDestroyExternalMemory") &&
           load(m, a.importExternalSemaphore, "cuImportExternalSemaphore") &&
           load(m, a.destroyExternalSemaphore, "cuDestroyExternalSemaphore") &&
           load(m, a.waitExternalSemaphoresAsync, "cuWaitExternalSemaphoresAsync") &&
           load(m, a.signalExternalSemaphoresAsync, "cuSignalExternalSemaphoresAsync") &&
           load(m, a.getMappedMipmappedArray, "cuExternalMemoryGetMappedMipmappedArray") &&
           load(m, a.mipmappedArrayGetLevel, "cuMipmappedArrayGetLevel") && load(m, a.memAlloc, "cuMemAlloc_v2") &&
           load(m, a.memFree, "cuMemFree_v2") && load(m, a.memcpy2DAsync, "cuMemcpy2DAsync_v2");
}
}  // namespace cu

constexpr const char* kTrtRtx = "NvTensorRTRTXExecutionProvider";

std::filesystem::path exeDirectory() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (n < path.size()) {
            path.resize(n);
            break;
        }
        path.resize(path.size() * 2);
    }
    return std::filesystem::path(path).parent_path();
}

Error cudaError(int r, const char* what) {
    return Error{.code = ErrorCode::Platform, .message = std::string(what) + " failed (CUresult " + std::to_string(r) + ")",
                 .platformCode = r};
}

template <class F>
auto guarded(const char* what, F&& f) -> decltype(f()) {
    try {
        return f();
    } catch (const Ort::Exception& e) {
        return makeError(ErrorCode::Platform, std::string(what) + ": " + e.what());
    } catch (const std::exception& e) {
        return makeError(ErrorCode::Unknown, std::string(what) + ": " + e.what());
    }
}

}  // namespace

const char* providerName(Provider p) noexcept {
    switch (p) {
        case Provider::TensorRtRtx: return "TensorRT-RTX";
        case Provider::DirectML: return "DirectML";
        case Provider::Cpu: return "CPU";
    }
    return "?";
}

Result<void> loadInferenceLibraries() {
    static std::mutex   mutex;
    static bool         loaded = false;
    std::scoped_lock    lock(mutex);
    if (loaded) return {};
    const auto dir = exeDirectory();
    for (const wchar_t* dll : {L"DirectML.dll", L"onnxruntime.dll"}) {
        const auto path = dir / dll;
        if (::LoadLibraryExW(path.c_str(), nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) == nullptr) {
            return makeError(ErrorCode::NotFound,
                             "Windows ML runtime missing next to the executable (" + path.filename().string() + ")",
                             static_cast<std::int64_t>(::GetLastError()));
        }
    }
    // The delay-loaded imports now bind to the copies loaded above.
    const OrtApi* api = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    if (api == nullptr) return makeError(ErrorCode::Unsupported, "onnxruntime.dll is older than the headers");
    Ort::InitApi(api);
    loaded = true;
    return {};
}

// ---------------------------------------------------------------- runtime

struct InferenceRuntime::Impl {
    gpu::GpuDevice* device = nullptr;
    RuntimeOptions  options;
    Provider        provider = Provider::Cpu;
    Ort::Env        env{nullptr};

    // Input fence: D3D11 (output thread) signals, the provider's queue waits.
    ComPtr<ID3D12Device>  d3d12;
    ComPtr<ID3D12Fence>   fence12;
    HANDLE                fenceHandle = nullptr;
    ComPtr<ID3D11Fence>   fence11;
    std::atomic<std::uint64_t> fenceValue{0};
    // Output fence: the provider's queue signals when GPU outputs are written, D3D11 waits.
    ComPtr<ID3D12Fence>   outFence12;
    HANDLE                outFenceHandle = nullptr;
    ComPtr<ID3D11Fence>   outFence11;
    std::uint64_t         outFenceValue = 0;  // tracking thread only

    // TensorRT-RTX
    cu::Api               cuda;
    cu::Device            cudaDevice = -1;
    cu::Context           cudaContext = nullptr;
    cu::Stream            stream = nullptr;
    cu::ExtSemaphore      semaphore = nullptr;
    cu::ExtSemaphore      outSemaphore = nullptr;
    Ort::ConstEpDevice    trtDevice{nullptr};

    // DirectML
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDMLDevice>         dml;
    const OrtDmlApi*           dmlApi = nullptr;

    ~Impl() {
        if (semaphore != nullptr) cuda.destroyExternalSemaphore(semaphore);
        if (outSemaphore != nullptr) cuda.destroyExternalSemaphore(outSemaphore);
        if (stream != nullptr) cuda.streamDestroy(stream);
        if (cudaContext != nullptr) cuda.primaryCtxRelease(cudaDevice);
        if (fenceHandle != nullptr) ::CloseHandle(fenceHandle);
        if (outFenceHandle != nullptr) ::CloseHandle(outFenceHandle);
    }

    Result<void> createSharedFence() {
        ComPtr<IDXGIFactory4> factory;
        if (const HRESULT hr = ::CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)); FAILED(hr)) {
            return makeHResultError(hr, "DXGI factory");
        }
        ComPtr<IDXGIAdapter1> adapter;
        if (const HRESULT hr = factory->EnumAdapterByLuid(device->adapter().luid, IID_PPV_ARGS(&adapter)); FAILED(hr)) {
            return makeHResultError(hr, "find the engine adapter for D3D12");
        }
        if (const HRESULT hr = ::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d3d12));
            FAILED(hr)) {
            return makeHResultError(hr, "D3D12 device");
        }
        auto create = [&](ComPtr<ID3D12Fence>& f12, HANDLE& handle, ComPtr<ID3D11Fence>& f11) -> Result<void> {
            if (const HRESULT hr = d3d12->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&f12)); FAILED(hr)) {
                return makeHResultError(hr, "shared fence");
            }
            if (const HRESULT hr = d3d12->CreateSharedHandle(f12.Get(), nullptr, GENERIC_ALL, nullptr, &handle);
                FAILED(hr)) {
                return makeHResultError(hr, "shared fence handle");
            }
            if (const HRESULT hr = device->device().OpenSharedFence(handle, IID_PPV_ARGS(&f11)); FAILED(hr)) {
                return makeHResultError(hr, "open the shared fence on D3D11");
            }
            return {};
        };
        if (auto r = create(fence12, fenceHandle, fence11); !r) return r;
        if (auto r = create(outFence12, outFenceHandle, outFence11); !r) return r;
        return {};
    }

    Result<void> setUpTensorRtRtx() {
        const auto lib = exeDirectory() / L"Microsoft.Windows.AI.MachineLearning.dll";
        if (::LoadLibraryExW(lib.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) ==
            nullptr) {
            return makeError(ErrorCode::NotFound, "Microsoft.Windows.AI.MachineLearning.dll missing");
        }
        WinMLEpCatalogHandle catalog = nullptr;
        if (const HRESULT hr = WinMLEpCatalogCreate(&catalog); FAILED(hr)) return makeHResultError(hr, "EP catalog");
        WinMLEpHandle ep = nullptr;
        std::string   path;
        HRESULT       hr = WinMLEpCatalogFindProvider(catalog, kTrtRtx, nullptr, &ep);
        if (SUCCEEDED(hr)) hr = WinMLEpEnsureReady(ep);  // may download it once (ADR-0006)
        if (SUCCEEDED(hr)) {
            std::size_t size = 0;
            hr = WinMLEpGetLibraryPathSize(ep, &size);
            path.resize(size);
            if (SUCCEEDED(hr)) hr = WinMLEpGetLibraryPath(ep, size, path.data(), nullptr);
            while (!path.empty() && path.back() == '\0') path.pop_back();
        }
        WinMLEpCatalogRelease(catalog);
        if (FAILED(hr)) return makeHResultError(hr, "TensorRT-RTX from the Windows ML catalog");

        if (!cu::loadApi(cuda)) return makeError(ErrorCode::Unsupported, "no NVIDIA driver (nvcuda.dll)");
        if (const int r = cuda.init(0); r != 0) return std::unexpected(cudaError(r, "cuInit"));
        int count = 0;
        cuda.deviceGetCount(&count);
        for (int i = 0; i < count && cudaDevice < 0; ++i) {
            cu::Device d = 0;
            char       luid[8] = {};
            unsigned   mask = 0;
            if (cuda.deviceGet(&d, i) == 0 && cuda.deviceGetLuid(luid, &mask, d) == 0 &&
                std::memcmp(luid, &device->adapter().luid, sizeof(luid)) == 0) {
                cudaDevice = d;
            }
        }
        if (cudaDevice < 0) return makeError(ErrorCode::Unsupported, "the engine adapter is not a CUDA device");
        if (const int r = cuda.primaryCtxRetain(&cudaContext, cudaDevice); r != 0) {
            return std::unexpected(cudaError(r, "cuDevicePrimaryCtxRetain"));
        }
        cuda.ctxSetCurrent(cudaContext);
        if (const int r = cuda.streamCreate(&stream, 1 /*non-blocking*/); r != 0) {
            return std::unexpected(cudaError(r, "cuStreamCreate"));
        }
        cu::ExtSemHandleDesc sd{};
        sd.type = cu::kExtSemD3D12Fence;
        sd.handle.win32.handle = fenceHandle;
        if (const int r = cuda.importExternalSemaphore(&semaphore, &sd); r != 0) {
            return std::unexpected(cudaError(r, "import the shared fence into CUDA"));
        }
        sd.handle.win32.handle = outFenceHandle;
        if (const int r = cuda.importExternalSemaphore(&outSemaphore, &sd); r != 0) {
            return std::unexpected(cudaError(r, "import the output fence into CUDA"));
        }
        return guarded("register TensorRT-RTX", [&]() -> Result<void> {
            env.RegisterExecutionProviderLibrary(kTrtRtx, std::filesystem::path(path).wstring());
            for (const auto& d : env.GetEpDevices()) {
                if (std::string_view(d.EpName()) == kTrtRtx) {
                    trtDevice = d;
                    return {};
                }
            }
            return makeError(ErrorCode::NotFound, "TensorRT-RTX offers no device");
        });
    }

    Result<void> setUpDirectML() {
        const D3D12_COMMAND_QUEUE_DESC qd{D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
        if (const HRESULT hr = d3d12->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)); FAILED(hr)) {
            return makeHResultError(hr, "DirectML queue");
        }
        HMODULE dll = ::GetModuleHandleW(L"DirectML.dll");  // the Windows ML copy, loaded above
        using CreateFn = HRESULT(WINAPI*)(ID3D12Device*, DML_CREATE_DEVICE_FLAGS, REFIID, void**);
        auto create = dll != nullptr
                          ? reinterpret_cast<CreateFn>(reinterpret_cast<void*>(::GetProcAddress(dll, "DMLCreateDevice")))
                          : nullptr;
        if (create == nullptr) return makeError(ErrorCode::NotFound, "DirectML.dll");
        if (const HRESULT hr = create(d3d12.Get(), DML_CREATE_DEVICE_FLAG_NONE, IID_PPV_ARGS(&dml)); FAILED(hr)) {
            return makeHResultError(hr, "DirectML device");
        }
        return guarded("DirectML API", [&]() -> Result<void> {
            Ort::ThrowOnError(Ort::GetApi().GetExecutionProviderApi("DML", ORT_API_VERSION,
                                                                    reinterpret_cast<const void**>(&dmlApi)));
            return {};
        });
    }
};

InferenceRuntime::InferenceRuntime() : impl_(std::make_unique<Impl>()) {}
InferenceRuntime::~InferenceRuntime() = default;

Result<std::unique_ptr<InferenceRuntime>> InferenceRuntime::create(gpu::GpuDevice& device,
                                                                   const RuntimeOptions& options) {
    if (auto loaded = loadInferenceLibraries(); !loaded) return std::unexpected(loaded.error());
    std::unique_ptr<InferenceRuntime> rt(new InferenceRuntime());
    Impl& s = *rt->impl_;
    s.device = &device;
    s.options = options;
    if (auto r = guarded("ONNX Runtime environment", [&]() -> Result<void> {
            s.env = Ort::Env(ORT_LOGGING_LEVEL_WARNING, "danji");
            return {};
        });
        !r) {
        return std::unexpected(r.error());
    }

    const bool wantsGpu = std::ranges::any_of(options.preference, [](Provider p) { return p != Provider::Cpu; });
    if (wantsGpu) {
        if (auto r = s.createSharedFence(); !r) {
            log::warn("tracking: no shared fence ({}); GPU providers unavailable", r.error().message);
        }
    }
    for (const Provider p : options.preference) {
        Result<void> ready;
        if (p == Provider::Cpu) {
            ready = {};
        } else if (!s.fence11) {
            continue;
        } else if (p == Provider::TensorRtRtx) {
            ready = s.setUpTensorRtRtx();
        } else {
            ready = s.setUpDirectML();
        }
        if (ready) {
            s.provider = p;
            log::info("tracking: inference on {} ({})", providerName(p),
                      std::filesystem::path(device.adapter().description).string());
            return rt;
        }
        log::warn("tracking: {} unavailable: {}", providerName(p), ready.error().message);
    }
    return makeError(ErrorCode::Unsupported, "no inference provider is available");
}

Provider InferenceRuntime::provider() const noexcept { return impl_->provider; }

std::uint64_t InferenceRuntime::signalInputs(ID3D11DeviceContext4& context) {
    if (!impl_->fence11) return 0;
    const std::uint64_t value = impl_->fenceValue.fetch_add(1) + 1;
    context.Signal(impl_->fence11.Get(), value);
    context.Flush();
    return value;
}

void InferenceRuntime::waitForOutputs(ID3D11DeviceContext4& context, std::uint64_t fence) {
    if (impl_->outFence11 && fence > 0) context.Wait(impl_->outFence11.Get(), fence);
}

// ---------------------------------------------------------------- model

namespace {

TensorInfo describe(const std::string& name, const Ort::TypeInfo& type) {
    TensorInfo t;
    t.name = name;
    t.shape = type.GetTensorTypeAndShapeInfo().GetShape();
    t.elements = 1;
    for (auto& d : t.shape) {
        if (d < 1) d = 1;  // dynamic batch -> 1
        t.elements *= static_cast<std::size_t>(d);
    }
    return t;
}

constexpr UINT kRowBytes = kTensorRowFloats * sizeof(float);  // 256: aligned for D3D12 copies

// A tensor in a D3D11 texture (64 floats per row) shared with the provider: as a
// CUDA array for TensorRT-RTX, as a D3D12 texture for DirectML.
struct SharedTexture {
    std::uint32_t                     rows = 0;
    ComPtr<ID3D11Texture2D>           texture;
    ComPtr<ID3D11UnorderedAccessView> uav;  // inputs: written by the preprocessing shader
    ComPtr<ID3D11ShaderResourceView>  srv;  // outputs: read by D3D11 passes
    HANDLE                            handle = nullptr;
    cu::ExtMemory                     mem = nullptr;
    cu::Array                         array = nullptr;
    ComPtr<ID3D12Resource>            texture12;
};

// The provider's linear copy of a tensor, bound to the session.
struct DeviceBuffer {
    cu::DevicePtr          cuda = 0;
    ComPtr<ID3D12Resource> buffer12;
    void*                  dmlAllocation = nullptr;
    Ort::Value             value{nullptr};
};

// A GPU output: the provider writes `buffer`, which is copied into alternating slots.
struct GpuOutput {
    std::size_t                                      index = 0;
    DeviceBuffer                                     buffer;
    std::array<SharedTexture, 2>                     slots;
    std::array<ComPtr<ID3D12CommandAllocator>, 2>    allocators;  // DirectML: one recorded copy per slot
    std::array<ComPtr<ID3D12GraphicsCommandList>, 2> copies;
    unsigned                                         next = 0;
    GpuTensorView                                    last;
};

}  // namespace

struct InferenceModel::Impl {
    InferenceRuntime::Impl* rt = nullptr;
    Ort::Session            session{nullptr};
    TensorInfo              input;
    std::vector<TensorInfo> outputs;
    std::vector<std::vector<float>> outputData;    // CPU outputs
    std::vector<Ort::Value>         outputValues;  // per output: CPU tensor or the GPU output's buffer
    std::vector<float>              hostInput;
    Ort::Value                      hostTensor{nullptr};

    // GPU input: the preprocessing shader writes `inputTexture`, copied into `inputBuffer`.
    SharedTexture                     inputTexture;
    DeviceBuffer                      inputBuffer;
    ComPtr<ID3D12CommandAllocator>    inputAllocator;
    ComPtr<ID3D12GraphicsCommandList> inputCopy;
    std::vector<GpuOutput>            gpuOutputs;

    ~Impl() {
        // Ort values only reference this memory; free it after the session is gone.
        session = Ort::Session{nullptr};
        release(inputTexture);
        release(inputBuffer);
        for (auto& o : gpuOutputs) {
            release(o.buffer);
            for (auto& slot : o.slots) release(slot);
        }
    }

    void release(SharedTexture& t) {
        if (t.mem != nullptr) rt->cuda.destroyExternalMemory(t.mem);
        if (t.handle != nullptr) ::CloseHandle(t.handle);
        t = {};
    }
    void release(DeviceBuffer& b) {
        b.value = Ort::Value{nullptr};
        if (b.dmlAllocation != nullptr && rt->dmlApi != nullptr) rt->dmlApi->FreeGPUAllocation(b.dmlAllocation);
        if (b.cuda != 0) rt->cuda.memFree(b.cuda);
        b = {};
    }

    Result<void> createShared(SharedTexture& t, std::size_t elements, bool forInput) {
        t.rows = tensorTextureRows(elements);
        D3D11_TEXTURE2D_DESC d{kTensorRowFloats, t.rows, 1, 1, DXGI_FORMAT_R32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT,
                               static_cast<UINT>(D3D11_BIND_SHADER_RESOURCE |
                                                 (forInput ? D3D11_BIND_UNORDERED_ACCESS : 0)),
                               0, D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE};
        auto& dev = rt->device->device();
        if (const HRESULT hr = dev.CreateTexture2D(&d, nullptr, &t.texture); FAILED(hr)) {
            return makeHResultError(hr, "tensor texture");
        }
        const HRESULT view = forInput ? dev.CreateUnorderedAccessView(t.texture.Get(), nullptr, &t.uav)
                                      : dev.CreateShaderResourceView(t.texture.Get(), nullptr, &t.srv);
        if (FAILED(view)) return makeHResultError(view, "tensor texture view");
        ComPtr<IDXGIResource1> dxgi;
        t.texture.As(&dxgi);
        if (const HRESULT hr = dxgi->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &t.handle); FAILED(hr)) {
            return makeHResultError(hr, "tensor texture handle");
        }
        if (rt->provider == Provider::TensorRtRtx) {
            const D3D12_RESOURCE_DESC td{D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, kTensorRowFloats, t.rows, 1, 1,
                                         DXGI_FORMAT_R32_FLOAT, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN,
                                         D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
            const auto info = rt->d3d12->GetResourceAllocationInfo(0, 1, &td);
            auto& cuda = rt->cuda;
            cuda.ctxSetCurrent(rt->cudaContext);
            cu::ExtMemHandleDesc md{};
            md.type = cu::kExtMemD3D11Resource;
            md.handle.win32.handle = t.handle;
            md.size = info.SizeInBytes;
            md.flags = cu::kExtMemDedicated;
            if (const int r = cuda.importExternalMemory(&t.mem, &md); r != 0) {
                return std::unexpected(cudaError(r, "import a tensor texture into CUDA"));
            }
            cu::ExtMemMipmappedArrayDesc ad{};
            ad.arrayDesc = {kTensorRowFloats, t.rows, 0, cu::kFormatFloat, 1, 0};
            ad.numLevels = 1;
            cu::MipmappedArray mip = nullptr;
            if (const int r = cuda.getMappedMipmappedArray(&mip, t.mem, &ad); r != 0) {
                return std::unexpected(cudaError(r, "map a tensor texture"));
            }
            if (const int r = cuda.mipmappedArrayGetLevel(&t.array, mip, 0); r != 0) {
                return std::unexpected(cudaError(r, "tensor texture level"));
            }
        } else if (const HRESULT hr = rt->d3d12->OpenSharedHandle(t.handle, IID_PPV_ARGS(&t.texture12)); FAILED(hr)) {
            return makeHResultError(hr, "open a tensor texture on D3D12");
        }
        return {};
    }

    Result<void> createBuffer(DeviceBuffer& b, const TensorInfo& info) {
        const std::size_t bytes = static_cast<std::size_t>(tensorTextureRows(info.elements)) * kRowBytes;
        if (rt->provider == Provider::TensorRtRtx) {
            rt->cuda.ctxSetCurrent(rt->cudaContext);
            if (const int r = rt->cuda.memAlloc(&b.cuda, bytes); r != 0) {
                return std::unexpected(cudaError(r, "CUDA tensor"));
            }
        } else {
            const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
                                             D3D12_MEMORY_POOL_UNKNOWN, 0, 0};
            D3D12_RESOURCE_DESC bd{};
            bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bd.Width = bytes;
            bd.Height = 1;
            bd.DepthOrArraySize = 1;
            bd.MipLevels = 1;
            bd.SampleDesc = {1, 0};
            bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            bd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (const HRESULT hr = rt->d3d12->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd,
                                                                      D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                                      IID_PPV_ARGS(&b.buffer12));
                FAILED(hr)) {
                return makeHResultError(hr, "DirectML tensor buffer");
            }
        }
        return guarded("device tensor", [&]() -> Result<void> {
            if (rt->provider == Provider::TensorRtRtx) {
                b.value = Ort::Value::CreateTensor(rt->trtDevice.GetMemoryInfo(OrtDeviceMemoryType_DEFAULT),
                                                   reinterpret_cast<void*>(b.cuda), info.elements * sizeof(float),
                                                   info.shape.data(), info.shape.size(),
                                                   ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT);
            } else {
                Ort::ThrowOnError(rt->dmlApi->CreateGPUAllocationFromD3DResource(b.buffer12.Get(), &b.dmlAllocation));
                const Ort::MemoryInfo dmlMemory("DML", OrtDeviceAllocator, 0, OrtMemTypeDefault);
                b.value = Ort::Value::CreateTensor(dmlMemory, b.dmlAllocation, info.elements * sizeof(float),
                                                   info.shape.data(), info.shape.size(),
                                                   ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT);
            }
            return {};
        });
    }

    // DirectML: records a copy between a tensor texture and a buffer.
    Result<void> recordCopy(ComPtr<ID3D12CommandAllocator>& allocator, ComPtr<ID3D12GraphicsCommandList>& list,
                            const SharedTexture& t, const DeviceBuffer& b, bool toBuffer) {
        auto& d12 = *rt->d3d12.Get();
        if (const HRESULT hr = d12.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
            FAILED(hr)) {
            return makeHResultError(hr, "copy allocator");
        }
        if (const HRESULT hr = d12.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
                                                     IID_PPV_ARGS(&list));
            FAILED(hr)) {
            return makeHResultError(hr, "copy list");
        }
        D3D12_TEXTURE_COPY_LOCATION buffer{};
        buffer.pResource = b.buffer12.Get();
        buffer.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        buffer.PlacedFootprint.Footprint = {DXGI_FORMAT_R32_FLOAT, kTensorRowFloats, t.rows, 1, kRowBytes};
        D3D12_TEXTURE_COPY_LOCATION texture{};
        texture.pResource = t.texture12.Get();
        texture.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        // Both resources start in COMMON (buffers decay to it after every
        // ExecuteCommandLists) and are promoted to the copy states implicitly.
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        if (toBuffer) {
            list->CopyTextureRegion(&buffer, 0, 0, 0, &texture, nullptr);
            barrier.Transition.pResource = b.buffer12.Get();  // DirectML reads it as a UAV
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        } else {
            list->CopyTextureRegion(&texture, 0, 0, 0, &buffer, nullptr);
            barrier.Transition.pResource = t.texture12.Get();  // a written texture does not decay: back to COMMON
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
        }
        list->ResourceBarrier(1, &barrier);
        if (const HRESULT hr = list->Close(); FAILED(hr)) return makeHResultError(hr, "close a copy list");
        return {};
    }

    Result<void> bindGpuInput() {
        if (auto r = createShared(inputTexture, input.elements, true); !r) return r;
        if (auto r = createBuffer(inputBuffer, input); !r) return r;
        if (rt->provider == Provider::DirectML) return recordCopy(inputAllocator, inputCopy, inputTexture, inputBuffer, true);
        return {};
    }

    Result<void> bindGpuOutput(std::size_t index) {
        GpuOutput& o = gpuOutputs.emplace_back();
        o.index = index;
        if (auto r = createBuffer(o.buffer, outputs[index]); !r) return r;
        for (std::size_t k = 0; k < o.slots.size(); ++k) {
            if (auto r = createShared(o.slots[k], outputs[index].elements, false); !r) return r;
            if (rt->provider == Provider::DirectML) {
                if (auto r = recordCopy(o.allocators[k], o.copies[k], o.slots[k], o.buffer, false); !r) return r;
            }
        }
        return {};
    }

    Result<void> runBound(Ort::Value& in) {
        return guarded("inference", [&]() -> Result<void> {
            Ort::IoBinding io(session);
            io.BindInput(input.name.c_str(), in);
            for (std::size_t i = 0; i < outputs.size(); ++i) io.BindOutput(outputs[i].name.c_str(), outputValues[i]);
            session.Run(Ort::RunOptions{nullptr}, io);
            io.SynchronizeOutputs();
            return {};
        });
    }

    // After a run: copies each GPU output into its next slot and signals the output fence.
    Result<void> publishGpuOutputs() {
        if (gpuOutputs.empty()) return {};
        const std::uint64_t value = ++rt->outFenceValue;
        for (GpuOutput& o : gpuOutputs) {
            SharedTexture& slot = o.slots[o.next];
            if (rt->provider == Provider::TensorRtRtx) {
                cu::Memcpy2D c{};
                c.srcMemoryType = cu::kMemoryTypeDevice;
                c.srcDevice = o.buffer.cuda;
                c.srcPitch = kRowBytes;
                c.dstMemoryType = cu::kMemoryTypeArray;
                c.dstArray = slot.array;
                c.WidthInBytes = kRowBytes;
                c.Height = slot.rows;
                if (const int r = rt->cuda.memcpy2DAsync(&c, rt->stream); r != 0) {
                    return std::unexpected(cudaError(r, "copy a GPU output"));
                }
            } else {
                ID3D12CommandList* lists[] = {o.copies[o.next].Get()};
                rt->queue->ExecuteCommandLists(1, lists);
            }
            o.last = {slot.srv.Get(), value};
            o.next ^= 1u;
        }
        if (rt->provider == Provider::TensorRtRtx) {
            cu::ExtSemSignalParams sp{};
            sp.params.fence.value = value;
            if (const int r = rt->cuda.signalExternalSemaphoresAsync(&rt->outSemaphore, &sp, 1, rt->stream); r != 0) {
                return std::unexpected(cudaError(r, "signal the output fence"));
            }
        } else if (const HRESULT hr = rt->queue->Signal(rt->outFence12.Get(), value); FAILED(hr)) {
            return makeHResultError(hr, "signal the output fence");
        }
        return {};
    }

    Result<void> finishRun(Result<void> ran) {
        if (ran) ran = publishGpuOutputs();
        if (rt->provider == Provider::TensorRtRtx) rt->cuda.streamSynchronize(rt->stream);
        return ran;
    }
};

InferenceModel::InferenceModel() : impl_(std::make_unique<Impl>()) {}
InferenceModel::~InferenceModel() = default;

Result<std::unique_ptr<InferenceModel>> InferenceModel::load(InferenceRuntime& runtime,
                                                             const std::filesystem::path& file,
                                                             const ModelOptions& options) {
    std::unique_ptr<InferenceModel> model(new InferenceModel());
    Impl& m = *model->impl_;
    m.rt = &runtime.impl();
    auto& rt = *m.rt;
    const bool gpu = rt.provider != Provider::Cpu;

    auto created = guarded("load model", [&]() -> Result<void> {
        Ort::SessionOptions so;
        so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        switch (rt.provider) {
            case Provider::TensorRtRtx: {
                so.AddConfigEntry("session.disable_cpu_ep_fallback", "1");  // a fallback is silent and slow (P5)
                std::unordered_map<std::string, std::string> opts{
                    {"has_user_compute_stream", "1"},
                    {"user_compute_stream", std::to_string(reinterpret_cast<std::uintptr_t>(rt.stream))},
                };
                if (!rt.options.trtCacheDir.empty()) {
                    std::error_code ec;
                    std::filesystem::create_directories(rt.options.trtCacheDir, ec);
                    opts["nv_runtime_cache_path"] = rt.options.trtCacheDir.string();
                }
                so.AppendExecutionProvider_V2(rt.env, {rt.trtDevice}, opts);
                break;
            }
            case Provider::DirectML:
                so.AddConfigEntry("session.disable_cpu_ep_fallback", "1");
                so.DisableMemPattern();
                so.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
                Ort::ThrowOnError(rt.dmlApi->SessionOptionsAppendExecutionProvider_DML1(so, rt.dml.Get(), rt.queue.Get()));
                break;
            case Provider::Cpu: break;
        }
        m.session = Ort::Session(rt.env, file.c_str(), so);

        Ort::AllocatorWithDefaultOptions alloc;
        if (m.session.GetInputCount() != 1) return makeError(ErrorCode::Unsupported, "model must have one input");
        m.input = describe(m.session.GetInputNameAllocated(0, alloc).get(), m.session.GetInputTypeInfo(0));
        for (std::size_t i = 0; i < m.session.GetOutputCount(); ++i) {
            m.outputs.push_back(describe(m.session.GetOutputNameAllocated(i, alloc).get(), m.session.GetOutputTypeInfo(i)));
        }
        m.hostInput.resize(m.input.elements);
        const Ort::MemoryInfo cpu = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        m.hostTensor = Ort::Value::CreateTensor<float>(cpu, m.hostInput.data(), m.hostInput.size(),
                                                       m.input.shape.data(), m.input.shape.size());
        return {};
    });
    if (!created) return std::unexpected(created.error());

    for (const std::size_t i : options.gpuOutputs) {
        if (i >= m.outputs.size()) return makeError(ErrorCode::InvalidArgument, "no such model output");
    }
    // Image models get a shared input texture; others (blendshapes) take CPU input only.
    if (gpu && model->isImageInput()) {
        if (auto r = m.bindGpuInput(); !r) return std::unexpected(r.error());
    }
    if (gpu) {
        for (const std::size_t i : options.gpuOutputs) {
            if (auto r = m.bindGpuOutput(i); !r) return std::unexpected(r.error());
        }
    }
    auto bound = guarded("bind outputs", [&]() -> Result<void> {
        const Ort::MemoryInfo cpu = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        m.outputData.resize(m.outputs.size());
        for (std::size_t i = 0; i < m.outputs.size(); ++i) {
            const auto onGpu = std::ranges::find(m.gpuOutputs, i, &GpuOutput::index);
            if (onGpu != m.gpuOutputs.end()) {
                m.outputValues.push_back(Ort::Value{nullptr});  // placeholder, replaced below
                continue;
            }
            auto& data = m.outputData[i];
            data.resize(m.outputs[i].elements);
            m.outputValues.push_back(Ort::Value::CreateTensor<float>(cpu, data.data(), data.size(),
                                                                     m.outputs[i].shape.data(),
                                                                     m.outputs[i].shape.size()));
        }
        return {};
    });
    if (!bound) return std::unexpected(bound.error());
    for (auto& o : m.gpuOutputs) {
        // The session writes the provider's buffer; IoBinding takes a non-owning view of it.
        m.outputValues[o.index] = Ort::Value::CreateTensor(o.buffer.value.GetTensorMemoryInfo(),
                                                           o.buffer.value.GetTensorMutableRawData(),
                                                           m.outputs[o.index].elements * sizeof(float),
                                                           m.outputs[o.index].shape.data(),
                                                           m.outputs[o.index].shape.size(),
                                                           ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT);
    }
    log::info("tracking: loaded {} on {}{}", file.filename().string(), providerName(rt.provider),
              m.gpuOutputs.empty() ? "" : " (GPU outputs)");
    return model;
}

const TensorInfo& InferenceModel::input() const noexcept { return impl_->input; }
bool InferenceModel::isImageInput() const noexcept {
    return impl_->input.shape.size() == 4 && impl_->input.shape[3] == 3;
}
Size2D InferenceModel::inputSize() const noexcept {
    if (!isImageInput()) return {};
    return {static_cast<std::uint32_t>(impl_->input.shape[2]), static_cast<std::uint32_t>(impl_->input.shape[1])};
}
const std::vector<TensorInfo>& InferenceModel::outputs() const noexcept { return impl_->outputs; }
ID3D11UnorderedAccessView* InferenceModel::inputUav() const noexcept { return impl_->inputTexture.uav.Get(); }

std::span<const float> InferenceModel::output(std::size_t i) const noexcept {
    return i < impl_->outputData.size() ? std::span<const float>(impl_->outputData[i]) : std::span<const float>{};
}

GpuTensorView InferenceModel::gpuOutput(std::size_t i) const noexcept {
    const auto it = std::ranges::find(impl_->gpuOutputs, i, &GpuOutput::index);
    return it != impl_->gpuOutputs.end() ? it->last : GpuTensorView{};
}

Result<void> InferenceModel::run(std::uint64_t fenceValue) {
    Impl& m = *impl_;
    if (!m.inputBuffer.value) return makeError(ErrorCode::Unsupported, "this model has no GPU input");
    auto& rt = *m.rt;
    if (rt.provider == Provider::TensorRtRtx) {
        rt.cuda.ctxSetCurrent(rt.cudaContext);
        cu::ExtSemWaitParams wp{};
        wp.params.fence.value = fenceValue;
        if (const int r = rt.cuda.waitExternalSemaphoresAsync(&rt.semaphore, &wp, 1, rt.stream); r != 0) {
            return std::unexpected(cudaError(r, "wait for the tensor"));
        }
        cu::Memcpy2D c{};
        c.srcMemoryType = cu::kMemoryTypeArray;
        c.srcArray = m.inputTexture.array;
        c.dstMemoryType = cu::kMemoryTypeDevice;
        c.dstDevice = m.inputBuffer.cuda;
        c.dstPitch = kRowBytes;
        c.WidthInBytes = kRowBytes;
        c.Height = m.inputTexture.rows;
        if (const int r = rt.cuda.memcpy2DAsync(&c, rt.stream); r != 0) {
            return std::unexpected(cudaError(r, "copy the tensor"));
        }
    } else {
        if (const HRESULT hr = rt.queue->Wait(rt.fence12.Get(), fenceValue); FAILED(hr)) {
            return makeHResultError(hr, "wait for the tensor");
        }
        ID3D12CommandList* lists[] = {m.inputCopy.Get()};
        rt.queue->ExecuteCommandLists(1, lists);
    }
    return m.finishRun(m.runBound(m.inputBuffer.value));
}

Result<void> InferenceModel::runHost(std::span<const float> nhwc) {
    Impl& m = *impl_;
    if (nhwc.size() != m.hostInput.size()) return makeError(ErrorCode::InvalidArgument, "input size mismatch");
    std::ranges::copy(nhwc, m.hostInput.begin());
    if (m.rt->provider == Provider::TensorRtRtx) m.rt->cuda.ctxSetCurrent(m.rt->cudaContext);
    return m.finishRun(m.runBound(m.hostTensor));
}

}  // namespace danji::tracking::detail
