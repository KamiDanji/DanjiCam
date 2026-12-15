// P5b prototype (throwaway): get a D3D11-preprocessed tensor into an inference EP
// without a CPU round trip, and compare that with the readback path.
//   danji_inference_interop --model face.onnx --ep trtrtx|dml [--frames N]
//
// D3D11 can only share textures (it rejects shared buffers both ways), so the
// engine writes the NHWC tensor into a shared R32_FLOAT texture of (W*3) x H texels:
//   TensorRT-RTX: CUDA imports it as an array; cuMemcpy2DAsync copies it into the tensor.
//   DirectML: D3D12 opens it; CopyTextureRegion on DML's queue copies it into the tensor buffer.
// A shared fence orders the D3D11 write before the copy and inference, all on the GPU.
#include <danji/gpu/gpu_device.h>

#include <DirectML.h>
#include <WinMLEpCatalog.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dml_provider_factory.h>
#include <dxgi1_6.h>
#include <onnxruntime_cxx_api.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

// ---- Minimal CUDA driver API (nvcuda.dll ships with the NVIDIA driver; no toolkit) ----
namespace cu {
using Result = int;
using Device = int;
using Context = struct CUctx_st*;
using Stream = struct CUstream_st*;
using DevicePtr = unsigned long long;
using ExtMemory = struct CUextMemory_st*;
using ExtSemaphore = struct CUextSemaphore_st*;
constexpr int kExtMemD3D11Resource = 6;
constexpr unsigned kExtMemDedicated = 1;
constexpr int kExtSemD3D12Fence = 4;
struct ExtMemHandleDesc {
    int type;
    union {
        int fd;
        struct {
            void*       handle;
            const void* name;
        } win32;
        const void* nvSciBufObject;
    } handle;
    unsigned long long size;
    unsigned int       flags;
    unsigned int       reserved[16];
};
struct ExtSemHandleDesc {
    int type;
    union {
        int fd;
        struct {
            void*       handle;
            const void* name;
        } win32;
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
using Array = struct CUarray_st*;
using MipmappedArray = struct CUmipmappedArray_st*;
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
constexpr int kFormatFloat = 0x20;
constexpr int kMemoryTypeDevice = 2;
constexpr int kMemoryTypeArray = 3;
struct Api {
    Result (*init)(unsigned);
    Result (*deviceGetCount)(int*);
    Result (*deviceGet)(Device*, int);
    Result (*deviceGetLuid)(char*, unsigned*, Device);
    Result (*primaryCtxRetain)(Context*, Device);
    Result (*ctxPushCurrent)(Context);
    Result (*streamCreate)(Stream*, unsigned);
    Result (*streamSynchronize)(Stream);
    Result (*importExternalMemory)(ExtMemory*, const ExtMemHandleDesc*);
    Result (*importExternalSemaphore)(ExtSemaphore*, const ExtSemHandleDesc*);
    Result (*waitExternalSemaphoresAsync)(const ExtSemaphore*, const ExtSemWaitParams*, unsigned, Stream);
    Result (*getMappedMipmappedArray)(MipmappedArray*, ExtMemory, const ExtMemMipmappedArrayDesc*);
    Result (*mipmappedArrayGetLevel)(Array*, MipmappedArray, unsigned);
    Result (*memAlloc)(DevicePtr*, std::size_t);
    Result (*memcpy2DAsync)(const Memcpy2D*, Stream);
};
template <class F>
void load(HMODULE m, F& f, const char* name) {
    f = reinterpret_cast<F>(reinterpret_cast<void*>(::GetProcAddress(m, name)));
    if (f == nullptr) {
        std::printf("FAILED: nvcuda.dll has no %s\n", name);
        std::exit(1);
    }
}
Api loadApi() {
    HMODULE m = ::LoadLibraryW(L"nvcuda.dll");
    if (m == nullptr) {
        std::printf("FAILED: nvcuda.dll not found (no NVIDIA driver)\n");
        std::exit(1);
    }
    Api a{};
    load(m, a.init, "cuInit");
    load(m, a.deviceGetCount, "cuDeviceGetCount");
    load(m, a.deviceGet, "cuDeviceGet");
    load(m, a.deviceGetLuid, "cuDeviceGetLuid");
    load(m, a.primaryCtxRetain, "cuDevicePrimaryCtxRetain");
    load(m, a.ctxPushCurrent, "cuCtxPushCurrent_v2");
    load(m, a.streamCreate, "cuStreamCreate");
    load(m, a.streamSynchronize, "cuStreamSynchronize");
    load(m, a.importExternalMemory, "cuImportExternalMemory");
    load(m, a.importExternalSemaphore, "cuImportExternalSemaphore");
    load(m, a.waitExternalSemaphoresAsync, "cuWaitExternalSemaphoresAsync");
    load(m, a.getMappedMipmappedArray, "cuExternalMemoryGetMappedMipmappedArray");
    load(m, a.mipmappedArrayGetLevel, "cuMipmappedArrayGetLevel");
    load(m, a.memAlloc, "cuMemAlloc_v2");
    load(m, a.memcpy2DAsync, "cuMemcpy2DAsync_v2");
    return a;
}
}  // namespace cu

void check(HRESULT hr, const char* what) {
    if (FAILED(hr)) {
        std::printf("FAILED: %s (hr=0x%08X)\n", what, static_cast<unsigned>(hr));
        std::exit(1);
    }
}
void checkCu(cu::Result r, const char* what) {
    if (r != 0) {
        std::printf("FAILED: %s (CUresult=%d)\n", what, r);
        std::exit(1);
    }
}

double nowMs() {
    static const double f = [] {
        LARGE_INTEGER v;
        ::QueryPerformanceFrequency(&v);
        return static_cast<double>(v.QuadPart);
    }();
    LARGE_INTEGER v;
    ::QueryPerformanceCounter(&v);
    return static_cast<double>(v.QuadPart) * 1000.0 / f;
}

struct Stats {
    std::vector<double> v;
    void add(double x) { v.push_back(x); }
    double pct(double q) {
        if (v.empty()) return 0;
        std::sort(v.begin(), v.end());
        return v[static_cast<std::size_t>(q * static_cast<double>(v.size() - 1))];
    }
};

constexpr const char* kPreprocessHlsl = R"(
Texture2D<float4> src : register(t0);
SamplerState samp : register(s0);
RWTexture2D<float> dst : register(u0);
cbuffer Crop : register(b0) { float4 crop; uint width; uint height; uint2 pad; };
[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID) {
    if (id.x >= width || id.y >= height) return;
    float2 uv = crop.xy + (float2(id.xy) + 0.5) / float2(width, height) * crop.zw;
    float3 c = src.SampleLevel(samp, uv, 0).rgb;
    uint x = id.x * 3;   // NHWC row, RGB, [0,1]
    dst[uint2(x + 0, id.y)] = c.r;
    dst[uint2(x + 1, id.y)] = c.g;
    dst[uint2(x + 2, id.y)] = c.b;
}
)";

struct alignas(16) CropConstants {
    float    x, y, w, h;
    unsigned width, height, pad0, pad1;
};

std::string epLibraryPath(const char* epName) {
    WinMLEpCatalogHandle catalog = nullptr;
    check(WinMLEpCatalogCreate(&catalog), "WinMLEpCatalogCreate");
    WinMLEpHandle ep = nullptr;
    check(WinMLEpCatalogFindProvider(catalog, epName, nullptr, &ep), "WinMLEpCatalogFindProvider");
    const double t0 = nowMs();
    check(WinMLEpEnsureReady(ep), "WinMLEpEnsureReady");
    std::size_t size = 0;
    check(WinMLEpGetLibraryPathSize(ep, &size), "WinMLEpGetLibraryPathSize");
    std::string path(size, '\0');
    check(WinMLEpGetLibraryPath(ep, size, path.data(), nullptr), "WinMLEpGetLibraryPath");
    path.resize(std::strlen(path.c_str()));
    std::printf("EP %s ready in %.0f ms: %s\n", epName, nowMs() - t0, path.c_str());
    WinMLEpCatalogRelease(catalog);
    return path;
}

}  // namespace

int main(int argc, char** argv) {
    std::string modelPath, epArg = "trtrtx";
    int frames = 500;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--model" && i + 1 < argc) modelPath = argv[++i];
        else if (a == "--ep" && i + 1 < argc) epArg = argv[++i];
        else if (a == "--frames" && i + 1 < argc) frames = std::atoi(argv[++i]);
    }
    if (modelPath.empty()) {
        std::printf("usage: danji_inference_interop --model m.onnx --ep trtrtx|dml [--frames N]\n");
        return 2;
    }
    const bool trt = epArg == "trtrtx";

    // ---- D3D11 engine device and the D3D12 device on the same adapter ----
    auto gpu = danji::gpu::GpuDevice::create({});
    if (!gpu) {
        std::printf("FAILED: GpuDevice: %s\n", gpu.error().message.c_str());
        return 1;
    }
    ID3D11Device5&        d11 = (*gpu)->device();
    ID3D11DeviceContext4& c11 = (*gpu)->immediateContext();
    const LUID            luid = (*gpu)->adapter().luid;
    std::printf("Adapter: %ls\n", (*gpu)->adapter().description.c_str());

    ComPtr<IDXGIFactory4> factory;
    check(::CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");
    ComPtr<IDXGIAdapter1> adapter;
    check(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter)), "EnumAdapterByLuid");
    ComPtr<ID3D12Device> d12;
    check(::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d12)), "D3D12CreateDevice");

    // ---- ORT session: input shape [1, H, W, 3] float ----
    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "p5b");
    Ort::SessionOptions so;
    so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    so.AddConfigEntry("session.disable_cpu_ep_fallback", "1");

    cu::Api      cuda{};
    cu::Stream   stream = nullptr;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDMLDevice>         dmlDevice;
    const OrtDmlApi*           dmlApi = nullptr;
    const OrtMemoryInfo*       deviceMem = nullptr;
    Ort::MemoryInfo            dmlMem{nullptr};

    if (trt) {
        cuda = cu::loadApi();
        checkCu(cuda.init(0), "cuInit");
        int count = 0;
        checkCu(cuda.deviceGetCount(&count), "cuDeviceGetCount");
        cu::Device dev = -1;
        for (int i = 0; i < count && dev < 0; ++i) {
            cu::Device d = 0;
            checkCu(cuda.deviceGet(&d, i), "cuDeviceGet");
            char     l[8] = {};
            unsigned mask = 0;
            checkCu(cuda.deviceGetLuid(l, &mask, d), "cuDeviceGetLuid");
            if (std::memcmp(l, &luid, sizeof(l)) == 0) dev = d;
        }
        if (dev < 0) {
            std::printf("FAILED: no CUDA device matches the D3D11 adapter LUID\n");
            return 1;
        }
        cu::Context ctx = nullptr;
        checkCu(cuda.primaryCtxRetain(&ctx, dev), "cuDevicePrimaryCtxRetain");
        checkCu(cuda.ctxPushCurrent(ctx), "cuCtxPushCurrent");
        checkCu(cuda.streamCreate(&stream, 1 /*non-blocking*/), "cuStreamCreate");

        const std::string lib = epLibraryPath("NvTensorRTRTXExecutionProvider");
        env.RegisterExecutionProviderLibrary("NvTensorRTRTXExecutionProvider", std::wstring(lib.begin(), lib.end()));
        std::vector<Ort::ConstEpDevice> devices;
        for (const auto& d : env.GetEpDevices()) {
            std::printf("EP device: %s (%s), hardware type %d\n", d.EpName(), d.EpVendor(), static_cast<int>(d.Device().Type()));
            if (std::string(d.EpName()) == "NvTensorRTRTXExecutionProvider") devices.push_back(d);
        }
        if (devices.empty()) {
            std::printf("FAILED: no TensorRT-RTX EP device\n");
            return 1;
        }
        deviceMem = devices[0].GetMemoryInfo(OrtDeviceMemoryType_DEFAULT);
        so.AppendExecutionProvider_V2(env, {devices[0]},
                                      std::unordered_map<std::string, std::string>{
                                          {"has_user_compute_stream", "1"},
                                          {"user_compute_stream", std::to_string(reinterpret_cast<std::uintptr_t>(stream))},
                                      });
    } else {
        const D3D12_COMMAND_QUEUE_DESC qd{D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
        check(d12->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)), "CreateCommandQueue");
        HMODULE dml = ::LoadLibraryW(L"DirectML.dll");  // the Windows ML copy next to the exe
        using CreateFn = HRESULT(WINAPI*)(ID3D12Device*, DML_CREATE_DEVICE_FLAGS, REFIID, void**);
        auto create = reinterpret_cast<CreateFn>(reinterpret_cast<void*>(::GetProcAddress(dml, "DMLCreateDevice")));
        if (create == nullptr) {
            std::printf("FAILED: DirectML.dll\n");
            return 1;
        }
        check(create(d12.Get(), DML_CREATE_DEVICE_FLAG_NONE, IID_PPV_ARGS(&dmlDevice)), "DMLCreateDevice");
        Ort::ThrowOnError(Ort::GetApi().GetExecutionProviderApi("DML", ORT_API_VERSION,
                                                                reinterpret_cast<const void**>(&dmlApi)));
        so.DisableMemPattern();
        so.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
        Ort::ThrowOnError(dmlApi->SessionOptionsAppendExecutionProvider_DML1(so, dmlDevice.Get(), queue.Get()));
        dmlMem = Ort::MemoryInfo("DML", OrtDeviceAllocator, 0, OrtMemTypeDefault);
        deviceMem = dmlMem;
    }

    const double s0 = nowMs();
    Ort::Session session(env, std::wstring(modelPath.begin(), modelPath.end()).c_str(), so);
    std::printf("Session created in %.0f ms (CPU fallback disabled)\n", nowMs() - s0);

    auto inShape = session.GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
    if (inShape.size() != 4 || inShape[3] != 3) {
        std::printf("FAILED: expected an NHWC [1,H,W,3] input\n");
        return 1;
    }
    inShape[0] = 1;
    const UINT     tw = static_cast<UINT>(inShape[2]), th = static_cast<UINT>(inShape[1]);
    const UINT     elements = tw * th * 3;
    const UINT64   bytes = static_cast<UINT64>(elements) * sizeof(float);
    Ort::AllocatorWithDefaultOptions alloc;
    const std::string inName = session.GetInputNameAllocated(0, alloc).get();
    std::vector<std::string> outNames;
    for (std::size_t i = 0; i < session.GetOutputCount(); ++i) outNames.push_back(session.GetOutputNameAllocated(i, alloc).get());

    // ---- Shared tensor texture (D3D11, the engine) and fence (D3D12) ----
    const UINT rowFloats = tw * 3;
    D3D11_TEXTURE2D_DESC ttd{rowFloats, th, 1, 1, DXGI_FORMAT_R32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT,
                             D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, 0,
                             D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE};
    ComPtr<ID3D11Texture2D> tensor11;
    check(d11.CreateTexture2D(&ttd, nullptr, &tensor11), "D3D11 shared tensor texture");
    ComPtr<IDXGIResource1> dxgiTensor;
    check(tensor11.As(&dxgiTensor), "IDXGIResource1");
    HANDLE tensorHandle = nullptr;
    check(dxgiTensor->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &tensorHandle), "tensor handle");
    ComPtr<ID3D11UnorderedAccessView> tensorUav;
    check(d11.CreateUnorderedAccessView(tensor11.Get(), nullptr, &tensorUav), "tensor UAV");
    ComPtr<ID3D12Resource> tensorTex12;
    check(d12->OpenSharedHandle(tensorHandle, IID_PPV_ARGS(&tensorTex12)), "D3D12 OpenSharedHandle(texture)");
    const D3D12_RESOURCE_DESC texDesc = tensorTex12->GetDesc();

    ComPtr<ID3D12Fence> fence12;
    check(d12->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&fence12)), "shared fence");
    HANDLE fenceHandle = nullptr;
    check(d12->CreateSharedHandle(fence12.Get(), nullptr, GENERIC_ALL, nullptr, &fenceHandle), "fence handle");
    ComPtr<ID3D11Fence> fence11;
    check(d11.OpenSharedFence(fenceHandle, IID_PPV_ARGS(&fence11)), "D3D11 OpenSharedFence");
    UINT64 fenceValue = 0;

    // ---- EP side: a linear tensor plus a GPU copy from the shared texture ----
    void*            dmlAllocation = nullptr;
    cu::DevicePtr    cudaTensor = 0;
    cu::ExtSemaphore cudaSem = nullptr;
    cu::Array        cudaArray = nullptr;
    ComPtr<ID3D12Resource>            tensorBuf12;
    ComPtr<ID3D12CommandAllocator>    copyAlloc;
    ComPtr<ID3D12GraphicsCommandList> copyList;
    if (trt) {
        const auto info = d12->GetResourceAllocationInfo(0, 1, &texDesc);
        cu::ExtMemHandleDesc md{};
        md.type = cu::kExtMemD3D11Resource;
        md.handle.win32.handle = tensorHandle;
        md.size = info.SizeInBytes;
        md.flags = cu::kExtMemDedicated;
        cu::ExtMemory mem = nullptr;
        checkCu(cuda.importExternalMemory(&mem, &md), "cuImportExternalMemory(D3D11 texture)");
        cu::ExtMemMipmappedArrayDesc ad{};
        ad.arrayDesc = {rowFloats, th, 0, cu::kFormatFloat, 1, 0};
        ad.numLevels = 1;
        cu::MipmappedArray mip = nullptr;
        checkCu(cuda.getMappedMipmappedArray(&mip, mem, &ad), "cuExternalMemoryGetMappedMipmappedArray");
        checkCu(cuda.mipmappedArrayGetLevel(&cudaArray, mip, 0), "cuMipmappedArrayGetLevel");
        checkCu(cuda.memAlloc(&cudaTensor, bytes), "cuMemAlloc");
        cu::ExtSemHandleDesc sd{};
        sd.type = cu::kExtSemD3D12Fence;
        sd.handle.win32.handle = fenceHandle;
        checkCu(cuda.importExternalSemaphore(&cudaSem, &sd), "cuImportExternalSemaphore");
    } else {
        const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0, 0};
        D3D12_RESOURCE_DESC bd{};
        bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bd.Width = bytes;
        bd.Height = 1;
        bd.DepthOrArraySize = 1;
        bd.MipLevels = 1;
        bd.SampleDesc = {1, 0};
        bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        bd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        check(d12->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                           IID_PPV_ARGS(&tensorBuf12)),
              "D3D12 tensor buffer");
        if ((rowFloats * sizeof(float)) % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT != 0) {
            std::printf("FAILED: row of %u bytes is not 256-byte aligned; a padded copy is needed for this model\n",
                        static_cast<unsigned>(rowFloats * sizeof(float)));
            return 1;
        }
        check(d12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&copyAlloc)), "allocator");
        check(d12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, copyAlloc.Get(), nullptr, IID_PPV_ARGS(&copyList)),
              "command list");
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = tensorBuf12.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint.Footprint = {DXGI_FORMAT_R32_FLOAT, rowFloats, th, 1, static_cast<UINT>(rowFloats * sizeof(float))};
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = tensorTex12.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        copyList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        // DML reads the tensor as a UAV.
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = tensorBuf12.Get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        copyList->ResourceBarrier(1, &barrier);
        check(copyList->Close(), "close copy list");
        Ort::ThrowOnError(dmlApi->CreateGPUAllocationFromD3DResource(tensorBuf12.Get(), &dmlAllocation));
    }
    void* devicePtr = trt ? reinterpret_cast<void*>(cudaTensor) : dmlAllocation;
    Ort::Value deviceInput = Ort::Value::CreateTensor(deviceMem, devicePtr, bytes, inShape.data(), inShape.size(),
                                                      ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT);

    // ---- Preprocess: "camera" texture -> NHWC tensor via compute shader ----
    std::vector<std::uint32_t> pixels(1920u * 1080u);
    for (UINT y = 0; y < 1080; ++y)
        for (UINT x = 0; x < 1920; ++x)
            pixels[y * 1920 + x] = (x * 255 / 1920) | ((y * 255 / 1080) << 8) | (((x ^ y) & 0xFF) << 16) | 0xFF000000u;
    D3D11_TEXTURE2D_DESC td{1920, 1080, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    const D3D11_SUBRESOURCE_DATA init{pixels.data(), 1920 * 4, 0};
    ComPtr<ID3D11Texture2D> camera;
    check(d11.CreateTexture2D(&td, &init, &camera), "camera texture");
    ComPtr<ID3D11ShaderResourceView> cameraSrv;
    check(d11.CreateShaderResourceView(camera.Get(), nullptr, &cameraSrv), "camera srv");
    ComPtr<ID3DBlob> code, errors;
    if (FAILED(::D3DCompile(kPreprocessHlsl, std::strlen(kPreprocessHlsl), "preprocess", nullptr, nullptr, "CSMain",
                            "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors))) {
        std::printf("FAILED: compile: %s\n", static_cast<const char*>(errors->GetBufferPointer()));
        return 1;
    }
    ComPtr<ID3D11ComputeShader> cs;
    check(d11.CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &cs), "cs");
    D3D11_SAMPLER_DESC smp{};
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ComPtr<ID3D11SamplerState> sampler;
    check(d11.CreateSamplerState(&smp, &sampler), "sampler");
    D3D11_BUFFER_DESC cbd{sizeof(CropConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    ComPtr<ID3D11Buffer> cb;
    check(d11.CreateBuffer(&cbd, nullptr, &cb), "cb");
    D3D11_TEXTURE2D_DESC std11 = ttd;
    std11.Usage = D3D11_USAGE_STAGING;
    std11.BindFlags = 0;
    std11.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    std11.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    check(d11.CreateTexture2D(&std11, nullptr, &staging), "staging");
    std::vector<float> hostInput(elements);
    Ort::MemoryInfo cpuMem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Value hostTensor = Ort::Value::CreateTensor<float>(cpuMem, hostInput.data(), elements, inShape.data(), inShape.size());

    auto preprocess = [&](int n) {
        D3D11_MAPPED_SUBRESOURCE m{};
        check(c11.Map(cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "map cb");
        const float jitter = 0.02f * static_cast<float>(n % 10);
        *static_cast<CropConstants*>(m.pData) = {0.3f + jitter, 0.2f, 0.25f, 0.45f, tw, th, 0, 0};
        c11.Unmap(cb.Get(), 0);
        c11.CSSetShader(cs.Get(), nullptr, 0);
        c11.CSSetShaderResources(0, 1, cameraSrv.GetAddressOf());
        c11.CSSetSamplers(0, 1, sampler.GetAddressOf());
        c11.CSSetConstantBuffers(0, 1, cb.GetAddressOf());
        c11.CSSetUnorderedAccessViews(0, 1, tensorUav.GetAddressOf(), nullptr);
        c11.Dispatch((tw + 15) / 16, (th + 15) / 16, 1);
        ID3D11UnorderedAccessView* none = nullptr;
        c11.CSSetUnorderedAccessViews(0, 1, &none, nullptr);
    };
    // GPU-side: make the EP's queue/stream wait for the D3D11 write.
    auto handOff = [&] {
        check(c11.Signal(fence11.Get(), ++fenceValue), "D3D11 Signal");
        c11.Flush();
        if (trt) {
            cu::ExtSemWaitParams wp{};
            wp.params.fence.value = fenceValue;
            checkCu(cuda.waitExternalSemaphoresAsync(&cudaSem, &wp, 1, stream), "cuWaitExternalSemaphoresAsync");
            cu::Memcpy2D c{};
            c.srcMemoryType = cu::kMemoryTypeArray;
            c.srcArray = cudaArray;
            c.dstMemoryType = cu::kMemoryTypeDevice;
            c.dstDevice = cudaTensor;
            c.dstPitch = rowFloats * sizeof(float);
            c.WidthInBytes = rowFloats * sizeof(float);
            c.Height = th;
            checkCu(cuda.memcpy2DAsync(&c, stream), "cuMemcpy2DAsync");
        } else {
            check(queue->Wait(fence12.Get(), fenceValue), "queue Wait");
            ID3D12CommandList* lists[] = {copyList.Get()};
            queue->ExecuteCommandLists(1, lists);
        }
    };
    HANDLE done = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    auto waitInference = [&] {
        if (trt) {
            checkCu(cuda.streamSynchronize(stream), "cuStreamSynchronize");
        } else {
            check(queue->Signal(fence12.Get(), ++fenceValue), "queue Signal");
            check(fence12->SetEventOnCompletion(fenceValue, done), "SetEventOnCompletion");
            ::WaitForSingleObject(done, INFINITE);
        }
    };
    auto readbackInput = [&] {
        c11.CopyResource(staging.Get(), tensor11.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check(c11.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m), "map staging");  // blocks until the GPU is done
        for (UINT y = 0; y < th; ++y) {
            std::memcpy(hostInput.data() + static_cast<std::size_t>(y) * rowFloats,
                        static_cast<const BYTE*>(m.pData) + static_cast<std::size_t>(y) * m.RowPitch, rowFloats * sizeof(float));
        }
        c11.Unmap(staging.Get(), 0);
    };

    // ---- Correctness: same preprocessed frame through both paths, outputs to CPU ----
    auto runToCpu = [&](Ort::Value& input) {
        Ort::IoBinding io(session);
        io.BindInput(inName.c_str(), input);
        for (const auto& o : outNames) io.BindOutput(o.c_str(), cpuMem);
        session.Run(Ort::RunOptions{nullptr}, io);
        waitInference();
        return io.GetOutputValues();
    };
    preprocess(0);
    handOff();
    auto viaInterop = runToCpu(deviceInput);
    readbackInput();
    auto viaHost = runToCpu(hostTensor);
    double maxDiff = 0, maxAbs = 0;
    for (std::size_t i = 0; i < viaHost.size(); ++i) {
        const auto  count = viaHost[i].GetTensorTypeAndShapeInfo().GetElementCount();
        const float* a = viaInterop[i].GetTensorData<float>();
        const float* b = viaHost[i].GetTensorData<float>();
        for (std::size_t k = 0; k < count; ++k) {
            maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(a[k] - b[k])));
            maxAbs = std::max(maxAbs, static_cast<double>(std::fabs(b[k])));
        }
    }
    std::printf("Correctness: interop vs readback outputs max |diff| = %.3g (max |value| %.3g)\n", maxDiff, maxAbs);

    // ---- Timing: outputs stay on the GPU in both paths ----
    Ort::IoBinding ioInterop(session), ioHost(session);
    ioInterop.BindInput(inName.c_str(), deviceInput);
    ioHost.BindInput(inName.c_str(), hostTensor);
    for (const auto& o : outNames) {
        ioInterop.BindOutput(o.c_str(), deviceMem);
        ioHost.BindOutput(o.c_str(), deviceMem);
    }
    Stats interopMs, hostMs, hostReadbackMs;
    for (int pass = 0; pass < 2; ++pass) {
        const bool interop = pass == 0;
        for (int n = 0; n < frames + 50; ++n) {
            const double t0 = nowMs();
            preprocess(n);
            if (interop) {
                handOff();
                session.Run(Ort::RunOptions{nullptr}, ioInterop);
            } else {
                const double r0 = nowMs();
                readbackInput();
                if (n >= 50) hostReadbackMs.add(nowMs() - r0);
                session.Run(Ort::RunOptions{nullptr}, ioHost);
            }
            waitInference();
            if (n >= 50) (interop ? interopMs : hostMs).add(nowMs() - t0);
        }
    }
    std::printf("\nRESULT ep=%s model=%s input=%ux%u frames=%d\n", epArg.c_str(), modelPath.c_str(), tw, th, frames);
    std::printf("  GPU path  (D3D11 -> shared texture -> GPU copy -> EP) p50=%.3f p99=%.3f ms\n", interopMs.pct(0.5), interopMs.pct(0.99));
    std::printf("  readback  (D3D11 -> CPU -> EP upload)                p50=%.3f p99=%.3f ms (of which readback p50=%.3f p99=%.3f)\n",
                hostMs.pct(0.5), hostMs.pct(0.99), hostReadbackMs.pct(0.5), hostReadbackMs.pct(0.99));
    ::CloseHandle(done);
    if (dmlAllocation != nullptr) Ort::ThrowOnError(dmlApi->FreeGPUAllocation(dmlAllocation));
    ::CloseHandle(tensorHandle);
    ::CloseHandle(fenceHandle);
    return 0;
}
