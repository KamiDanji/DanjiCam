// P2 prototype (throwaway): GPU budget of one 1080p60 output frame.
//   danji_gpu_budget [--working rgba16f|rgba8] [--camera 4k30|1080p60] [--seconds N] [--unpaced]
// Per output frame:
//   upload   camera NV12 from system memory (only when a camera frame is due)
//   convert  NV12 -> working format, scaled to 1920x1080
//   effects  8 full-screen passes (blur H/V, glow, distortion, chromatic,
//            grade, procedural sparkles, vignette + composite over the camera)
//   output   working -> NV12 1080p (Y and UV planes)
//   readback NV12 -> staging (3-deep ring), mapped 2 frames later into a CPU buffer
// Measures GPU time per stage with timestamp queries, CPU submit time, the
// readback map, heap allocations (global operator new) and texture creations
// per frame in steady state. Uses the engine's GpuDevice and TexturePool.
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>

#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

using Microsoft::WRL::ComPtr;

// ---- Heap allocation counter ---------------------------------------------------
namespace {
std::atomic<std::uint64_t> g_allocations{0};
}

void* operator new(std::size_t size) {
    g_allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void* operator new(std::size_t size, std::align_val_t align) {
    g_allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = ::_aligned_malloc(size == 0 ? 1 : size, static_cast<std::size_t>(align))) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { ::_aligned_free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { ::_aligned_free(p); }

namespace {

constexpr UINT kOutW = 1920, kOutH = 1080;
constexpr int kQueryFrames = 6;
constexpr int kStamps = 6;  // start, upload, convert, effects, output, copy
constexpr int kStaging = 3;

double nowMs() {
    static const double frequency = [] {
        LARGE_INTEGER f;
        ::QueryPerformanceFrequency(&f);
        return static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER now;
    ::QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * 1000.0 / frequency;
}

[[noreturn]] void die(const char* what, HRESULT hr) {
    std::printf("FAILED: %s (hr=0x%08X)\n", what, static_cast<unsigned>(hr));
    std::exit(1);
}
void check(HRESULT hr, const char* what) {
    if (FAILED(hr)) die(what, hr);
}

struct Stats {
    std::vector<double> v;
    void reserve(std::size_t n) { v.reserve(n); }
    void add(double x) {
        if (v.size() < v.capacity()) v.push_back(x);  // never reallocates while measuring
    }
    [[nodiscard]] double pct(double q) {
        if (v.empty()) return 0;
        std::sort(v.begin(), v.end());
        return v[static_cast<std::size_t>(q * (v.size() - 1))];
    }
    [[nodiscard]] double mean() const {
        double s = 0;
        for (double x : v) s += x;
        return v.empty() ? 0 : s / v.size();
    }
};

struct alignas(16) FrameConstants {
    float texelX, texelY, time, strength;
};

class Pipeline {
public:
    Pipeline(danji::gpu::GpuDevice& gpu, danji::gpu::PixelFormat working, UINT camW, UINT camH, bool deferred)
        : gpu_(gpu), device_(gpu.device()), ctx_(gpu.immediateContext()), pool_(gpu.device(), 4),
          working_(working), camW_(camW), camH_(camH) {
        if (deferred) {
            // As the Compose thread will: record on a deferred context, execute on the immediate one.
            check(device_.CreateDeferredContext(0, &deferred_), "deferred context");
        }
        compile();
        createResources();
        views_.reserve(64);
    }

    // Records and submits one output frame; returns CPU ms spent submitting.
    double frame(std::uint64_t n, bool newCameraFrame, const std::vector<BYTE>& camera, Stats& uploadMs,
                 Stats& readbackMs, std::uint64_t& readbackStalls) {
        const double t0 = nowMs();
        auto& q = queries_[n % kQueryFrames];
        ctx_.Begin(q.disjoint.Get());
        ctx_.End(q.stamps[0].Get());

        if (newCameraFrame) {
            const double u0 = nowMs();
            D3D11_MAPPED_SUBRESOURCE m{};
            check(ctx_.Map(camTex_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "map camera");
            auto* dst = static_cast<BYTE*>(m.pData);
            const BYTE* srcBytes = camera.data();
            for (UINT y = 0; y < camH_ * 3 / 2; ++y) {
                std::memcpy(dst + static_cast<std::size_t>(y) * m.RowPitch, srcBytes + static_cast<std::size_t>(y) * camW_, camW_);
            }
            ctx_.Unmap(camTex_.Get(), 0);
            uploadMs.add(nowMs() - u0);
        }
        ctx_.End(q.stamps[1].Get());

        rc_ = deferred_ ? static_cast<ID3D11DeviceContext*>(deferred_.Get()) : &ctx_;
        D3D11_MAPPED_SUBRESOURCE cb{};
        check(rc_->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &cb), "map constants");
        *static_cast<FrameConstants*>(cb.pData) = {1.0f / kOutW, 1.0f / kOutH, static_cast<float>(n) / 60.0f, 0.8f};
        rc_->Unmap(constants_.Get(), 0);

        const danji::gpu::TextureDesc desc{{kOutW, kOutH}, working_};
        auto camWork = acquire(desc, n);
        auto a = acquire(desc, n);
        auto b = acquire(desc, n);

        rc_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        rc_->VSSetShader(vs_.Get(), nullptr, 0);
        rc_->PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
        rc_->PSSetSamplers(0, 1, sampler_.GetAddressOf());

        pass(psConvert_, camYSrv_.Get(), camUVSrv_.Get(), rtv(camWork), kOutW, kOutH);
        if (!deferred_) ctx_.End(q.stamps[2].Get());

        pass(psBlurH_, srv(camWork), nullptr, rtv(a), kOutW, kOutH);
        pass(psBlurV_, srv(a), nullptr, rtv(b), kOutW, kOutH);
        pass(psGlow_, srv(camWork), srv(b), rtv(a), kOutW, kOutH);
        pass(psDistort_, srv(a), nullptr, rtv(b), kOutW, kOutH);
        pass(psChromatic_, srv(b), nullptr, rtv(a), kOutW, kOutH);
        pass(psGrade_, srv(a), nullptr, rtv(b), kOutW, kOutH);
        pass(psSparkles_, srv(b), nullptr, rtv(a), kOutW, kOutH);
        pass(psComposite_, srv(a), srv(camWork), rtv(b), kOutW, kOutH);
        if (!deferred_) ctx_.End(q.stamps[3].Get());

        pass(psOutputY_, srv(b), nullptr, outY_.Get(), kOutW, kOutH);
        pass(psOutputUV_, srv(b), nullptr, outUV_.Get(), kOutW / 2, kOutH / 2);
        if (deferred_) {
            // Deferred mode times the whole command list as "effects".
            const double r0 = nowMs();
            ComPtr<ID3D11CommandList> list;
            check(deferred_->FinishCommandList(FALSE, &list), "FinishCommandList");
            ctx_.End(q.stamps[2].Get());
            ctx_.ExecuteCommandList(list.Get(), FALSE);
            ctx_.End(q.stamps[3].Get());
            executeMs_ = nowMs() - r0;
        }
        ctx_.End(q.stamps[4].Get());

        ctx_.CopyResource(staging_[n % kStaging].Get(), output_.Get());
        ctx_.End(q.stamps[5].Get());
        ctx_.End(q.disjoint.Get());

        // Read back the frame copied 2 frames ago: it should be ready without waiting.
        if (n >= kStaging - 1) {
            const double r0 = nowMs();
            ID3D11Texture2D* staging = staging_[(n - (kStaging - 1)) % kStaging].Get();
            D3D11_MAPPED_SUBRESOURCE m{};
            HRESULT hr = ctx_.Map(staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
                ++readbackStalls;
                hr = ctx_.Map(staging, 0, D3D11_MAP_READ, 0, &m);
            }
            check(hr, "map staging");
            const auto* srcBytes = static_cast<const BYTE*>(m.pData);
            for (UINT y = 0; y < kOutH * 3 / 2; ++y) {
                std::memcpy(cpuOut_.data() + static_cast<std::size_t>(y) * kOutW, srcBytes + static_cast<std::size_t>(y) * m.RowPitch, kOutW);
            }
            ctx_.Unmap(staging, 0);
            readbackMs.add(nowMs() - r0);
        }
        ctx_.Flush();
        return nowMs() - t0;
    }

    // GPU ms per stage of frame `n`, or false if not ready / disjoint.
    bool results(std::uint64_t n, double (&stageMs)[kStamps - 1], double& totalMs) {
        auto& q = queries_[n % kQueryFrames];
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
        while (ctx_.GetData(q.disjoint.Get(), &disjoint, sizeof(disjoint), 0) == S_FALSE) {
            ::SwitchToThread();
        }
        if (disjoint.Disjoint) return false;
        UINT64 t[kStamps] = {};
        for (int i = 0; i < kStamps; ++i) {
            while (ctx_.GetData(q.stamps[i].Get(), &t[i], sizeof(t[i]), 0) == S_FALSE) ::SwitchToThread();
        }
        const double toMs = 1000.0 / static_cast<double>(disjoint.Frequency);
        for (int i = 0; i < kStamps - 1; ++i) stageMs[i] = static_cast<double>(t[i + 1] - t[i]) * toMs;
        totalMs = static_cast<double>(t[kStamps - 1] - t[0]) * toMs;
        return true;
    }

    [[nodiscard]] std::uint64_t texturesCreated() const { return pool_.texturesCreated(); }
    [[nodiscard]] std::uint64_t viewsCreated() const { return viewsCreated_; }
    [[nodiscard]] double lastExecuteMs() const { return executeMs_; }

private:
    struct Views {
        ComPtr<ID3D11ShaderResourceView> srv;
        ComPtr<ID3D11RenderTargetView>   rtv;
    };
    struct Queries {
        ComPtr<ID3D11Query> disjoint;
        ComPtr<ID3D11Query> stamps[kStamps];
    };

    std::shared_ptr<danji::gpu::GpuFrame> acquire(const danji::gpu::TextureDesc& desc, std::uint64_t n) {
        auto frame = pool_.acquire(desc, danji::FrameId{n}, danji::Clock::now());
        if (!frame) {
            std::printf("FAILED: pool acquire: %s\n", frame.error().message.c_str());
            std::exit(1);
        }
        return std::move(*frame);
    }

    // GpuFrame carries no views: cache them per pooled texture (finding for the contract).
    Views& views(const std::shared_ptr<danji::gpu::GpuFrame>& frame) {
        ID3D11Texture2D* texture = frame->texture.Get();
        auto it = views_.find(texture);
        if (it != views_.end()) return it->second;
        Views v;
        check(device_.CreateShaderResourceView(texture, nullptr, &v.srv), "create srv");
        check(device_.CreateRenderTargetView(texture, nullptr, &v.rtv), "create rtv");
        viewsCreated_ += 2;
        return views_.emplace(texture, std::move(v)).first->second;
    }
    ID3D11ShaderResourceView* srv(const std::shared_ptr<danji::gpu::GpuFrame>& f) { return views(f).srv.Get(); }
    ID3D11RenderTargetView* rtv(const std::shared_ptr<danji::gpu::GpuFrame>& f) { return views(f).rtv.Get(); }

    void pass(ID3D11PixelShader* ps, ID3D11ShaderResourceView* s0, ID3D11ShaderResourceView* s1,
              ID3D11RenderTargetView* target, UINT w, UINT h) {
        ID3D11ShaderResourceView* none[2] = {};
        rc_->PSSetShaderResources(0, 2, none);
        rc_->OMSetRenderTargets(1, &target, nullptr);
        const D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
        rc_->RSSetViewports(1, &vp);
        ID3D11ShaderResourceView* srvs[2] = {s0, s1};
        rc_->PSSetShaderResources(0, 2, srvs);
        rc_->PSSetShader(ps, nullptr, 0);
        rc_->Draw(3, 0);
        rc_->PSSetShaderResources(0, 2, none);
        ID3D11RenderTargetView* noTarget = nullptr;
        rc_->OMSetRenderTargets(1, &noTarget, nullptr);
    }

    void compile() {
        const char* entries[] = {"PSConvert",   "PSBlurH",  "PSBlurV",    "PSGlow",      "PSDistort", "PSChromatic",
                                 "PSGrade",     "PSSparkles", "PSComposite", "PSOutputY", "PSOutputUV"};
        auto build = [](const char* entry, const char* target) {
            ComPtr<ID3DBlob> code, errors;
            const HRESULT hr = ::D3DCompileFromFile(L"" P2_SHADER_PATH, nullptr, nullptr, entry, target,
                                                    D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
            if (FAILED(hr)) {
                std::printf("%s: %s\n", entry, errors ? static_cast<const char*>(errors->GetBufferPointer()) : "?");
                die("shader compile", hr);
            }
            return code;
        };
        auto vsCode = build("VSMain", "vs_5_0");
        check(device_.CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, &vs_), "vs");
        for (const char* entry : entries) {
            auto code = build(entry, "ps_5_0");
            ComPtr<ID3D11PixelShader> ps;
            check(device_.CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps), "ps");
            psStore_.push_back(ps);
            ps_.emplace(entry, ps.Get());
        }
        // Resolved once: per-frame name lookups would allocate (Debug string proxies).
        psConvert_ = ps_.at("PSConvert");
        psBlurH_ = ps_.at("PSBlurH");
        psBlurV_ = ps_.at("PSBlurV");
        psGlow_ = ps_.at("PSGlow");
        psDistort_ = ps_.at("PSDistort");
        psChromatic_ = ps_.at("PSChromatic");
        psGrade_ = ps_.at("PSGrade");
        psSparkles_ = ps_.at("PSSparkles");
        psComposite_ = ps_.at("PSComposite");
        psOutputY_ = ps_.at("PSOutputY");
        psOutputUV_ = ps_.at("PSOutputUV");
    }

    void createResources() {
        D3D11_SAMPLER_DESC s{};
        s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        s.MaxLOD = D3D11_FLOAT32_MAX;
        check(device_.CreateSamplerState(&s, &sampler_), "sampler");

        D3D11_BUFFER_DESC b{sizeof(FrameConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        check(device_.CreateBuffer(&b, nullptr, &constants_), "constants");

        D3D11_TEXTURE2D_DESC cam{camW_, camH_, 1, 1, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DYNAMIC,
                                 D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, 0};
        check(device_.CreateTexture2D(&cam, nullptr, &camTex_), "camera NV12 dynamic texture");
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
        sv.Format = DXGI_FORMAT_R8_UNORM;
        check(device_.CreateShaderResourceView(camTex_.Get(), &sv, &camYSrv_), "camera Y srv");
        sv.Format = DXGI_FORMAT_R8G8_UNORM;
        check(device_.CreateShaderResourceView(camTex_.Get(), &sv, &camUVSrv_), "camera UV srv");

        D3D11_TEXTURE2D_DESC out{kOutW, kOutH, 1, 1, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DEFAULT,
                                 D3D11_BIND_RENDER_TARGET, 0, 0};
        check(device_.CreateTexture2D(&out, nullptr, &output_), "output NV12");
        D3D11_RENDER_TARGET_VIEW_DESC rv{};
        rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rv.Format = DXGI_FORMAT_R8_UNORM;
        check(device_.CreateRenderTargetView(output_.Get(), &rv, &outY_), "output Y rtv");
        rv.Format = DXGI_FORMAT_R8G8_UNORM;
        check(device_.CreateRenderTargetView(output_.Get(), &rv, &outUV_), "output UV rtv");

        D3D11_TEXTURE2D_DESC st = out;
        st.Usage = D3D11_USAGE_STAGING;
        st.BindFlags = 0;
        st.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (auto& s2 : staging_) check(device_.CreateTexture2D(&st, nullptr, &s2), "staging");
        cpuOut_.resize(static_cast<std::size_t>(kOutW) * kOutH * 3 / 2);

        D3D11_QUERY_DESC qd{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        D3D11_QUERY_DESC qt{D3D11_QUERY_TIMESTAMP, 0};
        for (auto& q : queries_) {
            check(device_.CreateQuery(&qd, &q.disjoint), "query");
            for (auto& t : q.stamps) check(device_.CreateQuery(&qt, &t), "query");
        }
    }

    danji::gpu::GpuDevice&  gpu_;
    ID3D11Device5&          device_;
    ID3D11DeviceContext4&   ctx_;
    ComPtr<ID3D11DeviceContext> deferred_;
    ID3D11DeviceContext*    rc_ = nullptr;  // where passes are recorded this frame
    double                  executeMs_ = 0;
    danji::gpu::TexturePool pool_;
    danji::gpu::PixelFormat working_;
    UINT                    camW_, camH_;

    ComPtr<ID3D11VertexShader>                         vs_;
    std::vector<ComPtr<ID3D11PixelShader>>             psStore_;
    std::unordered_map<std::string, ID3D11PixelShader*> ps_;
    ID3D11PixelShader *psConvert_ = nullptr, *psBlurH_ = nullptr, *psBlurV_ = nullptr, *psGlow_ = nullptr, *psDistort_ = nullptr, *psChromatic_ = nullptr, *psGrade_ = nullptr, *psSparkles_ = nullptr, *psComposite_ = nullptr, *psOutputY_ = nullptr, *psOutputUV_ = nullptr;
    ComPtr<ID3D11SamplerState>                         sampler_;
    ComPtr<ID3D11Buffer>                               constants_;
    ComPtr<ID3D11Texture2D>                            camTex_, output_, staging_[kStaging];
    ComPtr<ID3D11ShaderResourceView>                   camYSrv_, camUVSrv_;
    ComPtr<ID3D11RenderTargetView>                     outY_, outUV_;
    std::vector<BYTE>                                  cpuOut_;
    Queries                                            queries_[kQueryFrames];
    std::unordered_map<ID3D11Texture2D*, Views>        views_;
    std::uint64_t                                      viewsCreated_ = 0;
};

}  // namespace

int main(int argc, char** argv) {
    bool rgba16 = true, cam4k = true, paced = true, deferred = false;
    int seconds = 30;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--working" && i + 1 < argc) rgba16 = std::string(argv[++i]) != "rgba8";
        else if (a == "--camera" && i + 1 < argc) cam4k = std::string(argv[++i]) != "1080p60";
        else if (a == "--seconds" && i + 1 < argc) seconds = std::atoi(argv[++i]);
        else if (a == "--unpaced") paced = false;
        else if (a == "--deferred") deferred = true;
    }
    const UINT camW = cam4k ? 3840 : 1920, camH = cam4k ? 2160 : 1080;

    auto gpu = danji::gpu::GpuDevice::create({});
    if (!gpu) {
        std::printf("FAILED: GpuDevice: %s\n", gpu.error().message.c_str());
        return 1;
    }
    std::printf("Adapter: %ls\n", (*gpu)->adapter().description.c_str());
    UINT support = 0;
    (*gpu)->device().CheckFormatSupport(DXGI_FORMAT_NV12, &support);
    std::printf("NV12 support: render target=%d, cpu lockable=%d\n", (support & D3D11_FORMAT_SUPPORT_RENDER_TARGET) != 0,
                (support & D3D11_FORMAT_SUPPORT_CPU_LOCKABLE) != 0);

    Pipeline pipeline(**gpu, rgba16 ? danji::gpu::PixelFormat::RGBA16F : danji::gpu::PixelFormat::RGBA8_sRGB, camW, camH, deferred);

    // A synthetic NV12 camera frame (gradient + noise).
    std::vector<BYTE> camera(static_cast<std::size_t>(camW) * camH * 3 / 2);
    for (std::size_t i = 0; i < camera.size(); ++i) camera[i] = static_cast<BYTE>((i * 7 + (i >> 11)) & 0xFF);

    const int warmup = 120;
    const int total = warmup + seconds * 60;
    Stats gpuStage[kStamps - 1], gpuTotal, cpuSubmit, upload, readback, execute;
    for (auto& s : gpuStage) s.reserve(total);
    for (Stats* s : {&gpuTotal, &cpuSubmit, &upload, &readback, &execute}) s->reserve(total);
    std::uint64_t stalls = 0, disjoint = 0;

    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    const double period = 1000.0 / 60.0;
    double next = nowMs();
    std::uint64_t allocStart = 0, texStart = 0, viewStart = 0;
    Stats dummy;
    dummy.reserve(0);
    std::uint64_t dummyStalls = 0;

    for (int n = 0; n < total; ++n) {
        const bool measuring = n >= warmup;
        if (n == warmup) {
            allocStart = g_allocations.load();
            texStart = pipeline.texturesCreated();
            viewStart = pipeline.viewsCreated();
        }
        const bool newCameraFrame = !cam4k || (n % 2 == 0);
        const double submit = pipeline.frame(static_cast<std::uint64_t>(n), newCameraFrame, camera,
                                             measuring ? upload : dummy, measuring ? readback : dummy,
                                             measuring ? stalls : dummyStalls);
        if (measuring) {
            cpuSubmit.add(submit);
            if (deferred) execute.add(pipeline.lastExecuteMs());
        }

        // Collect the GPU timings of the oldest in-flight frame.
        const int ready = n - (kQueryFrames - 1);
        if (ready >= warmup) {
            double stage[kStamps - 1], all = 0;
            if (pipeline.results(static_cast<std::uint64_t>(ready), stage, all)) {
                for (int i = 0; i < kStamps - 1; ++i) gpuStage[i].add(stage[i]);
                gpuTotal.add(all);
            } else {
                ++disjoint;
            }
        }

        if (paced) {
            next += period;
            const double wait = next - nowMs();
            if (wait > 0) {
                LARGE_INTEGER due;
                due.QuadPart = -static_cast<LONGLONG>(wait * 10'000.0);
                ::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
                ::WaitForSingleObject(timer, 1000);
            } else if (wait < -2 * period) {
                next = nowMs();
            }
        }
    }
    const std::uint64_t allocs = g_allocations.load() - allocStart;
    const std::uint64_t textures = pipeline.texturesCreated() - texStart;
    const std::uint64_t views = pipeline.viewsCreated() - viewStart;
    const double frames = seconds * 60.0;

    const char* names[kStamps - 1] = {"upload", "convert", "effects(8)", "output NV12", "readback copy"};
    std::printf("\nRESULT working=%s camera=%s %s frames=%.0f\n", rgba16 ? "RGBA16F" : "RGBA8_sRGB",
                cam4k ? "2160p30" : "1080p60", paced ? (deferred ? "paced60 deferred" : "paced60") : "unpaced", frames);
    for (int i = 0; i < kStamps - 1; ++i) {
        std::printf("  gpu %-14s mean=%.3f p50=%.3f p99=%.3f ms\n", names[i], gpuStage[i].mean(), gpuStage[i].pct(0.5),
                    gpuStage[i].pct(0.99));
    }
    std::printf("  GPU TOTAL          mean=%.3f p50=%.3f p99=%.3f max=%.3f ms (disjoint=%llu)\n", gpuTotal.mean(),
                gpuTotal.pct(0.5), gpuTotal.pct(0.99), gpuTotal.pct(1.0), disjoint);
    std::printf("  cpu submit         p50=%.3f p99=%.3f ms\n", cpuSubmit.pct(0.5), cpuSubmit.pct(0.99));
    if (deferred) std::printf("  cpu finish+execute p50=%.3f p99=%.3f ms\n", execute.pct(0.5), execute.pct(0.99));
    std::printf("  cpu upload memcpy  p50=%.3f p99=%.3f ms (per camera frame)\n", upload.pct(0.5), upload.pct(0.99));
    std::printf("  cpu readback map   p50=%.3f p99=%.3f ms, stalls=%llu\n", readback.pct(0.5), readback.pct(0.99), stalls);
    std::printf("  per frame: heap allocations=%.2f, textures created=%llu, views created=%llu\n", allocs / frames,
                textures, views);
    if (timer != nullptr) ::CloseHandle(timer);
    return 0;
}
