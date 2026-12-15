// Danji Cam — WIC-to-D3D11 Custom Asset Store (FR-13, ARCHITECTURE §4.6).
// Decodes local PNG/JPG/WebP images via Windows Imaging Component (WIC) into
// GPU-resident RGBA8_sRGB textures and exposes zero-allocation SRV lookups via IAssetResolver.
#pragma once

#include <danji/core/types.h>
#include <danji/vfx/effect.h>

#include <d3d11_4.h>
#include <wrl/client.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace danji::vfx {

struct AssetInfo {
    std::string           id;
    std::string           name;
    std::filesystem::path sourcePath;
    Size2D                size{};
    std::uint64_t         fileBytes = 0;
};

// Owns GPU textures for user-imported image assets (FR-13).
// Import/remove/release run on the render/control thread; resolveTexture() is
// lock-free/zero-allocation for read-only use on the render thread during render().
class AssetStore final : public IAssetResolver {
public:
    static constexpr std::uint64_t kMaxFileBytes = 16ULL * 1024ULL * 1024ULL;
    static constexpr std::uint32_t kMaxDimension = 4096U;

    AssetStore() = default;
    ~AssetStore() override = default;

    AssetStore(const AssetStore&) = delete;
    AssetStore& operator=(const AssetStore&) = delete;

    // Validates (format whitelist, size, dimensions), decodes via WIC, and uploads
    // to an immutable D3D11 RGBA8_sRGB texture + SRV.
    [[nodiscard]] Result<AssetInfo> importImage(ID3D11Device5& device,
                                                const std::filesystem::path& path);

    // Removes an imported asset and releases its GPU resources.
    bool remove(std::string_view assetId);

    // Re-uploads all registered assets after GPU device loss.
    Result<void> reloadAll(ID3D11Device5& device);

    // Drops all GPU textures/SRVs (device loss / shutdown) while keeping metadata for reloadAll().
    void releaseGpuResources() noexcept;

    [[nodiscard]] std::vector<AssetInfo> list() const;

    // IAssetResolver — render thread, zero allocations.
    [[nodiscard]] ID3D11ShaderResourceView* resolveTexture(
        std::string_view assetId) const noexcept override;

private:
    struct Record {
        AssetInfo                                info;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>  texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    std::map<std::string, Record, std::less<>> records_;
    std::uint64_t                              nextId_ = 1;
};

}  // namespace danji::vfx
