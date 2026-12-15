// Danji Cam — Thread-safe WIC-to-D3D11 Custom Asset Store (FR-13, ARCHITECTURE §4.6).
// Publishes immutable GPU texture tables through danji::LatestValue so the
// compose thread can resolve SRVs lock-free and allocation-free while the UI
// thread imports or removes assets concurrently.
#pragma once

#include <danji/core/latest_value.h>
#include <danji/core/types.h>
#include <danji/vfx/effect.h>

#include <d3d11_4.h>
#include <wrl/client.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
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

// Immutable per-frame view of loaded custom assets captured on the compose
// thread at frame start. Holding this snapshot for the duration of a frame
// guarantees all resolved SRVs stay alive even if the UI thread concurrently
// removes or reloads assets.
//
// Threading: capture on compose thread via AssetStore::captureSnapshot();
// resolveTexture() is lock-free and performs zero heap allocations.
class AssetSnapshot final : public IAssetResolver {
public:
    struct Record {
        AssetInfo                                        info;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>          texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };
    using Table = std::map<std::string, Record, std::less<>>;

    AssetSnapshot() = default;
    explicit AssetSnapshot(std::shared_ptr<const Table> table) noexcept
        : table_(std::move(table)) {}

    // IAssetResolver — compose thread, lock-free, zero heap allocations.
    // Returned SRV is borrowed and valid until this snapshot is destroyed;
    // caller must NOT Release() it. Returns nullptr if missing or unloaded.
    [[nodiscard]] ID3D11ShaderResourceView* resolveTexture(
        std::string_view assetId) const noexcept override;

private:
    std::shared_ptr<const Table> table_;
};

// Owns user-imported image assets (FR-13) and publishes immutable snapshots via
// danji::LatestValue.
//
// Threading rules:
// - Control/UI thread: importImage(), remove(), reloadAll(), releaseGpuResources(),
//   list(). COM must already be initialized on the calling thread for WIC decode.
// - Compose thread: captureSnapshot() once per frame (wait-free/short-lock read
//   of LatestValue), then pass &snapshot as EffectRenderContext::assets.
class AssetStore final {
public:
    static constexpr std::uint64_t kMaxFileBytes = 16ULL * 1024ULL * 1024ULL;
    static constexpr std::uint32_t kMaxDimension = 4096U;

    AssetStore();
    ~AssetStore() = default;

    AssetStore(const AssetStore&) = delete;
    AssetStore& operator=(const AssetStore&) = delete;

    // Control/UI thread (COM must be initialized on caller thread).
    // Validates format, size, and dimensions, decodes via WIC, uploads to an
    // immutable D3D11 RGBA8_sRGB texture + SRV, and publishes a new snapshot.
    [[nodiscard]] Result<AssetInfo> importImage(ID3D11Device5& device,
                                                const std::filesystem::path& path);

    // Control/UI thread. Publishes a new snapshot without the removed asset;
    // any in-flight compose frame keeps the old SRV alive until its snapshot drops.
    bool remove(std::string_view assetId);

    // Control/UI thread. Re-uploads all registered assets after GPU device loss
    // and publishes a fresh snapshot.
    Result<void> reloadAll(ID3D11Device5& device);

    // Control/UI thread. Publishes a snapshot with null SRVs so GPU resources
    // release once in-flight frames finish, while retaining metadata for reloadAll().
    void releaseGpuResources() noexcept;

    // Thread-safe metadata query.
    [[nodiscard]] std::vector<AssetInfo> list() const;

    // Compose thread. Captures the latest immutable snapshot for the current frame.
    [[nodiscard]] AssetSnapshot captureSnapshot() const noexcept;

private:
    using Record = AssetSnapshot::Record;
    using Table  = AssetSnapshot::Table;

    mutable std::mutex    writeMutex_;
    Table                 workingTable_;
    std::uint64_t         nextId_ = 1;
    LatestValue<Table>    published_;
};

}  // namespace danji::vfx
