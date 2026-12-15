#include <danji/gpu/texture_pool.h>

#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <format>
#include <iterator>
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

struct TexturePool::State {
    struct Bucket {
        TextureDesc                          desc;
        std::vector<ComPtr<ID3D11Texture2D>> idle;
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

    void giveBack(const TextureDesc& desc, ComPtr<ID3D11Texture2D> texture) {
        std::lock_guard lock(mutex);
        bucketFor(desc).idle.push_back(std::move(texture));
    }
};

TexturePool::TexturePool(ID3D11Device5& device, std::size_t maxTexturesPerDesc)
    : state_(std::make_shared<State>()) {
    state_->device = &device;
    state_->maxPerDesc = maxTexturesPerDesc;
}

TexturePool::~TexturePool() = default;

Result<std::shared_ptr<GpuFrame>> TexturePool::acquire(const TextureDesc& desc, FrameId id,
                                                       Timestamp captureTime) {
    ComPtr<ID3D11Texture2D> texture;
    {
        std::lock_guard lock(state_->mutex);
        State::Bucket& bucket = state_->bucketFor(desc);
        if (!bucket.idle.empty()) {
            texture = std::move(bucket.idle.back());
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
            if (const HRESULT hr = state_->device->CreateTexture2D(&d3dDesc, nullptr, &texture);
                FAILED(hr)) {
                return makeHResultError(hr, "TexturePool CreateTexture2D");
            }
            ++bucket.total;
            state_->created.fetch_add(1, std::memory_order_relaxed);
        }
    }

    auto* frame = new GpuFrame{
        .id = id, .captureTime = captureTime, .size = desc.size, .format = desc.format,
        .texture = texture};
    // The deleter keeps the shared state alive, so frames may outlive the pool object.
    return std::shared_ptr<GpuFrame>(frame, [state = state_, desc](GpuFrame* f) {
        state->giveBack(desc, std::move(f->texture));
        delete f;
    });
}

std::uint64_t TexturePool::texturesCreated() const noexcept {
    return state_->created.load(std::memory_order_relaxed);
}

std::size_t TexturePool::idleCount(const TextureDesc& desc) const {
    std::lock_guard lock(state_->mutex);
    auto it = std::ranges::find(state_->buckets, desc, &State::Bucket::desc);
    return it == state_->buckets.end() ? 0 : it->idle.size();
}

void TexturePool::trim() {
    std::vector<ComPtr<ID3D11Texture2D>> released;
    {
        std::lock_guard lock(state_->mutex);
        for (State::Bucket& bucket : state_->buckets) {
            bucket.total -= bucket.idle.size();
            std::ranges::move(bucket.idle, std::back_inserter(released));
            bucket.idle.clear();
        }
    }
    // Textures are released here, outside the lock.
}

}  // namespace danji::gpu
