// Danji Cam — Thread-safe WIC-to-D3D11 Custom Asset Store implementation (FR-13).
#include <danji/vfx/asset_store.h>

#include <wincodec.h>

#include <algorithm>
#include <cwctype>
#include <utility>
#include <vector>

namespace danji::vfx {
namespace {

struct DecodedImage {
    Size2D                    size{};
    std::vector<std::uint8_t> rgbaPixels;
};

bool isAllowedExtension(const std::filesystem::path& path) {
    std::wstring ext = path.extension().wstring();
    std::ranges::transform(ext, ext.begin(),
                           [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".webp";
}

// Requires COM to be initialized on the caller's thread (UI/control thread).
Result<DecodedImage> decodeImageWic(const std::filesystem::path& path) {
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        return makeError(ErrorCode::Platform,
                         "Failed to create WIC imaging factory (ensure COM is initialized on caller thread)",
                         hr);
    }

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                            WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) {
        return makeError(ErrorCode::InvalidArgument, "WIC failed to decode image file", hr);
    }

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) {
        return makeError(ErrorCode::InvalidArgument, "WIC failed to read image frame 0", hr);
    }

    UINT w = 0, h = 0;
    hr = frame->GetSize(&w, &h);
    if (FAILED(hr) || w == 0 || h == 0 || w > AssetStore::kMaxDimension ||
        h > AssetStore::kMaxDimension) {
        return makeError(ErrorCode::InvalidArgument,
                         "Image dimensions must be between 1x1 and 4096x4096");
    }

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) {
        return makeError(ErrorCode::Platform, "WIC CreateFormatConverter failed", hr);
    }

    hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
                               WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
        return makeError(ErrorCode::Platform, "WIC format conversion to RGBA32 failed", hr);
    }

    DecodedImage out;
    out.size          = Size2D{w, h};
    const UINT stride = w * 4U;
    out.rgbaPixels.resize(static_cast<std::size_t>(stride) * h);
    hr = converter->CopyPixels(nullptr, stride, static_cast<UINT>(out.rgbaPixels.size()),
                               out.rgbaPixels.data());
    if (FAILED(hr)) {
        return makeError(ErrorCode::Platform, "WIC CopyPixels failed", hr);
    }

    return out;
}

Result<std::pair<Microsoft::WRL::ComPtr<ID3D11Texture2D>,
                 Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>>>
uploadRgbaTexture(ID3D11Device5& device, const DecodedImage& img) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = img.size.width;
    desc.Height           = img.size.height;
    desc.MipLevels        = 1;
    desc.ArraySize        = 1;
    desc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem     = img.rgbaPixels.data();
    init.SysMemPitch = img.size.width * 4U;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    HRESULT hr = device.CreateTexture2D(&desc, &init, &tex);
    if (FAILED(hr)) {
        return makeError(ErrorCode::Platform, "CreateTexture2D for custom asset failed", hr);
    }

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    hr = device.CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr)) {
        return makeError(ErrorCode::Platform, "CreateShaderResourceView for custom asset failed", hr);
    }

    return std::pair{std::move(tex), std::move(srv)};
}

}  // namespace

ID3D11ShaderResourceView* AssetSnapshot::resolveTexture(std::string_view assetId) const noexcept {
    if (!table_) return nullptr;
    const auto it = table_->find(assetId);
    return it == table_->end() ? nullptr : it->second.srv.Get();
}

AssetStore::AssetStore() {
    published_.store(std::make_shared<const Table>());
}

Result<AssetInfo> AssetStore::importImage(ID3D11Device5& device, const std::filesystem::path& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec) ||
        !std::filesystem::is_regular_file(path, ec)) {
        return makeError(ErrorCode::NotFound, "Asset file does not exist");
    }

    if (!isAllowedExtension(path)) {
        return makeError(ErrorCode::InvalidArgument,
                         "Unsupported asset format; allowed: .png, .jpg, .jpeg, .webp");
    }

    const std::uint64_t bytes = std::filesystem::file_size(path, ec);
    if (ec || bytes == 0 || bytes > kMaxFileBytes) {
        return makeError(ErrorCode::InvalidArgument,
                         "Asset file size must be between 1 B and 16 MB");
    }

    // Decode & upload outside the lock so readers/writers are never blocked by I/O.
    auto decoded = decodeImageWic(path);
    if (!decoded) {
        return std::unexpected(decoded.error());
    }

    auto uploaded = uploadRgbaTexture(device, *decoded);
    if (!uploaded) {
        return std::unexpected(uploaded.error());
    }

    std::scoped_lock lock(writeMutex_);
    AssetInfo info;
    info.id         = "user.asset_" + std::to_string(nextId_++);
    info.name       = path.filename().string();
    info.sourcePath = path;
    info.size       = decoded->size;
    info.fileBytes  = bytes;

    Record rec;
    rec.info    = info;
    rec.texture = std::move(uploaded->first);
    rec.srv     = std::move(uploaded->second);
    workingTable_.emplace(info.id, std::move(rec));
    published_.store(std::make_shared<const Table>(workingTable_));
    return info;
}

bool AssetStore::remove(std::string_view assetId) {
    std::scoped_lock lock(writeMutex_);
    const auto it = workingTable_.find(assetId);
    if (it == workingTable_.end()) return false;
    workingTable_.erase(it);
    published_.store(std::make_shared<const Table>(workingTable_));
    return true;
}

Result<void> AssetStore::reloadAll(ID3D11Device5& device) {
    std::scoped_lock lock(writeMutex_);
    for (auto& [id, rec] : workingTable_) {
        auto decoded = decodeImageWic(rec.info.sourcePath);
        if (!decoded) return std::unexpected(decoded.error());
        auto uploaded = uploadRgbaTexture(device, *decoded);
        if (!uploaded) return std::unexpected(uploaded.error());
        rec.texture = std::move(uploaded->first);
        rec.srv     = std::move(uploaded->second);
    }
    published_.store(std::make_shared<const Table>(workingTable_));
    return {};
}

void AssetStore::releaseGpuResources() noexcept {
    try {
        std::scoped_lock lock(writeMutex_);
        for (auto& [id, rec] : workingTable_) {
            rec.srv.Reset();
            rec.texture.Reset();
        }
        published_.store(std::make_shared<const Table>(workingTable_));
    } catch (...) {
        // Best-effort publish on noexcept teardown.
    }
}

std::vector<AssetInfo> AssetStore::list() const {
    auto snap = published_.load();
    std::vector<AssetInfo> out;
    if (!snap) return out;
    out.reserve(snap->size());
    for (const auto& [id, rec] : *snap) {
        out.push_back(rec.info);
    }
    return out;
}

AssetSnapshot AssetStore::captureSnapshot() const noexcept {
    return AssetSnapshot(published_.load());
}

}  // namespace danji::vfx
