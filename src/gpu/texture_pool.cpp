#include <danji/gpu/texture_pool.h>

#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <format>
#include <iterator>
#include <memory>
#include <new>
#include <mutex>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace danji::gpu {

DXGI_FORMAT toDxgiFormat(PixelFormat format) noexcept {
    switch (format) {
        case PixelFormat::NV12: return DXGI_FORMAT_NV12;
        case PixelFormat::YUY2: return DXGI_FORMAT_YUY2;
        case PixelFormat::BGRA8: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case PixelFormat::RGBA8_sRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        case PixelFormat::RGBA16F: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case PixelFormat::R8: return DXGI_FORMAT_R8_UNORM;
        case PixelFormat::R16F: return DXGI_FORMAT_R16_FLOAT;
    }
    return DXGI_FORMAT_UNKNOWN;
}

namespace {

// Pool state, shared by the pool and every frame it hands out (frames may
// outlive the pool object).
// A pooled texture and its views, recycled together.
struct Pooled {
    ComPtr<ID3D11Texture2D>          texture;
    ComPtr<ID3D11ShaderResourceView> srv, srvUV;
    ComPtr<ID3D11RenderTargetView>   rtv, rtvUV;
};

struct PoolState {
    struct Bucket {
        TextureDesc         desc;
        std::vector<Pooled> idle;
        std::size_t                          total = 0;  // idle + in use
    };

    ComPtr<ID3D11Device5>      device;
    std::size_t                maxPerDesc = 0;
    mutable std::mutex         mutex;
    std::vector<Bucket>        buckets;  // few distinct descs: linear search is fastest
    std::atomic<std::uint64_t> created{0};

    Bucket& bucketFor(const TextureDesc& desc) {
        auto it = std::ranges::find(buckets, desc, &Bucket::desc);
        if (it == buckets.end()) {
            buckets.push_back(Bucket{.desc = desc, .idle = {}, .total = 0});
            buckets.back().idle.reserve(maxPerDesc);
            return buckets.back();
        }
        return *it;
    }

    void giveBack(const TextureDesc& desc, Pooled pooled) {
        std::lock_guard lock(mutex);
        bucketFor(desc).idle.push_back(std::move(pooled));
    }

    // Recycled storage for frame handles (shared_ptr control block plus
    // FrameHandle), so steady-state acquire/release performs no heap
    // allocation (ARCHITECTURE §6.1, P2). Blocks are only allocated while the
    // number of frames in flight grows, and freed with the state.
    static constexpr std::size_t kBlockBytes = 256;
    std::vector<void*> freeBlocks;  // guarded by mutex

    PoolState() = default;
    PoolState(const PoolState&) = delete;
    PoolState& operator=(const PoolState&) = delete;
    ~PoolState() {
        for (void* block : freeBlocks) ::operator delete(block);
    }

    void* takeBlock() {
        {
            std::lock_guard lock(mutex);
            if (!freeBlocks.empty()) {
                void* block = freeBlocks.back();
                freeBlocks.pop_back();
                return block;
            }
        }
        return ::operator new(kBlockBytes);
    }

    void returnBlock(void* block) noexcept {
        std::lock_guard lock(mutex);
        try {
            freeBlocks.push_back(block);  // grows only while frames in flight grow
        } catch (...) {
            ::operator delete(block);
        }
    }
};

// Allocator for std::allocate_shared that draws fixed-size blocks from PoolState.
template <class T>
struct BlockAllocator {
    using value_type = T;
    std::shared_ptr<PoolState> state;

    explicit BlockAllocator(std::shared_ptr<PoolState> s) noexcept : state(std::move(s)) {}
    template <class U>
    BlockAllocator(const BlockAllocator<U>& other) noexcept : state(other.state) {}  // NOLINT(google-explicit-constructor)

    static constexpr bool fits(std::size_t n) noexcept {
        return n * sizeof(T) <= PoolState::kBlockBytes && alignof(T) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__;
    }
    T* allocate(std::size_t n) {
        return static_cast<T*>(fits(n) ? state->takeBlock() : ::operator new(n * sizeof(T)));
    }
    void deallocate(T* p, std::size_t n) noexcept {
        if (fits(n)) {
            state->returnBlock(p);
        } else {
            ::operator delete(p);
        }
    }
    template <class U>
    friend bool operator==(const BlockAllocator& a, const BlockAllocator<U>& b) noexcept {
        return a.state == b.state;
    }
};

// Owns a pooled texture while handed out; returns it to the pool on destruction.
struct FrameHandle {
    GpuFrame                   frame;
    std::shared_ptr<PoolState> state;
    TextureDesc                desc;

    FrameHandle(GpuFrame f, std::shared_ptr<PoolState> s, const TextureDesc& d) noexcept
        : frame(std::move(f)), state(std::move(s)), desc(d) {}
    FrameHandle(const FrameHandle&) = delete;
    FrameHandle& operator=(const FrameHandle&) = delete;
    ~FrameHandle() {
        if (frame.texture) {
            state->giveBack(desc, Pooled{std::move(frame.texture), std::move(frame.srv), std::move(frame.srvUV),
                                         std::move(frame.rtv), std::move(frame.rtvUV)});
        }
    }
};

// Creates the views a texture's bind flags allow; planar formats get one view per plane.
Result<void> createViews(ID3D11Device5& device, const TextureDesc& desc, Pooled& p) {
    const bool planar = desc.format == PixelFormat::NV12;
    const DXGI_FORMAT plane0 = planar ? DXGI_FORMAT_R8_UNORM : toDxgiFormat(desc.format);
    if ((desc.bindFlags & D3D11_BIND_SHADER_RESOURCE) != 0) {
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
        sv.Format = plane0;
        if (const HRESULT hr = device.CreateShaderResourceView(p.texture.Get(), &sv, &p.srv); FAILED(hr)) {
            return makeHResultError(hr, "TexturePool CreateShaderResourceView");
        }
        if (planar) {
            sv.Format = DXGI_FORMAT_R8G8_UNORM;
            if (const HRESULT hr = device.CreateShaderResourceView(p.texture.Get(), &sv, &p.srvUV); FAILED(hr)) {
                return makeHResultError(hr, "TexturePool CreateShaderResourceView (chroma)");
            }
        }
    }
    if ((desc.bindFlags & D3D11_BIND_RENDER_TARGET) != 0) {
        D3D11_RENDER_TARGET_VIEW_DESC rv{};
        rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rv.Format = plane0;
        if (const HRESULT hr = device.CreateRenderTargetView(p.texture.Get(), &rv, &p.rtv); FAILED(hr)) {
            return makeHResultError(hr, "TexturePool CreateRenderTargetView");
        }
        if (planar) {
            rv.Format = DXGI_FORMAT_R8G8_UNORM;
            if (const HRESULT hr = device.CreateRenderTargetView(p.texture.Get(), &rv, &p.rtvUV); FAILED(hr)) {
                return makeHResultError(hr, "TexturePool CreateRenderTargetView (chroma)");
            }
        }
    }
    return {};
}

}  // namespace

struct TexturePool::State : PoolState {};

TexturePool::TexturePool(ID3D11Device5& device, std::size_t maxTexturesPerDesc)
    : state_(std::make_shared<State>()) {
    state_->device = &device;
    state_->maxPerDesc = maxTexturesPerDesc;
}

TexturePool::~TexturePool() = default;

Result<std::shared_ptr<GpuFrame>> TexturePool::acquire(const TextureDesc& desc, FrameId id,
                                                       Timestamp captureTime) {
    Pooled pooled;
    {
        std::lock_guard lock(state_->mutex);
        State::Bucket& bucket = state_->bucketFor(desc);
        if (!bucket.idle.empty()) {
            pooled = std::move(bucket.idle.back());
            bucket.idle.pop_back();
        } else if (bucket.total >= state_->maxPerDesc) {
            return makeError(ErrorCode::ResourceExhausted,
                             std::format("texture pool exhausted: {} textures of {}x{} format {} in use",
                                         bucket.total, desc.size.width, desc.size.height,
                                         static_cast<int>(desc.format)));
        } else {
            const D3D11_TEXTURE2D_DESC d3dDesc{
                .Width = desc.size.width,
                .Height = desc.size.height,
                .MipLevels = 1,
                .ArraySize = 1,
                .Format = toDxgiFormat(desc.format),
                .SampleDesc = {.Count = 1, .Quality = 0},
                .Usage = D3D11_USAGE_DEFAULT,
                .BindFlags = desc.bindFlags,
                .CPUAccessFlags = 0,
                .MiscFlags = desc.miscFlags,
            };
            if (const HRESULT hr = state_->device->CreateTexture2D(&d3dDesc, nullptr, &pooled.texture);
                FAILED(hr)) {
                return makeHResultError(hr, "TexturePool CreateTexture2D");
            }
            if (auto views = createViews(*state_->device.Get(), desc, pooled); !views) return std::unexpected(views.error());
            ++bucket.total;
            state_->created.fetch_add(1, std::memory_order_relaxed);
        }
    }

    std::shared_ptr<PoolState> state = state_;
    auto handle = std::allocate_shared<FrameHandle>(
        BlockAllocator<FrameHandle>(state),
        GpuFrame{.id = id, .captureTime = captureTime, .size = desc.size, .format = desc.format,
                 .texture = std::move(pooled.texture), .srv = std::move(pooled.srv),
                 .srvUV = std::move(pooled.srvUV), .rtv = std::move(pooled.rtv), .rtvUV = std::move(pooled.rtvUV)},
        state, desc);
    GpuFrame* frame = &handle->frame;
    return std::shared_ptr<GpuFrame>(std::move(handle), frame);  // aliasing: no allocation
}

std::uint64_t TexturePool::texturesCreated() const noexcept {
    return state_->created.load(std::memory_order_relaxed);
}

std::size_t TexturePool::idleCount(const TextureDesc& desc) const {
    std::lock_guard lock(state_->mutex);
    auto it = std::ranges::find(state_->buckets, desc, &PoolState::Bucket::desc);
    return it == state_->buckets.end() ? 0 : it->idle.size();
}

void TexturePool::trim() {
    std::vector<Pooled> released;
    {
        std::lock_guard lock(state_->mutex);
        for (PoolState::Bucket& bucket : state_->buckets) {
            bucket.total -= bucket.idle.size();
            std::ranges::move(bucket.idle, std::back_inserter(released));
            bucket.idle.clear();
        }
    }
    // Textures are released here, outside the lock.
}

}  // namespace danji::gpu
