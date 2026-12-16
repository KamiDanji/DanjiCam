// Offered media types, the offline frame and the frame pacer.
#include "source.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace danji::vcam::source {

namespace tp = transport;

const std::vector<MediaFormat>& offeredFormats() {
    // Q-08: 1080p60, 1080p30, 720p30, all from the app's 1080p60 render. NV12 first;
    // RGB32 for clients that cannot take NV12.
    static const std::vector<MediaFormat> formats{
        {MFVideoFormat_NV12, tp::PixelFormat::NV12, 1920, 1080, 60, 1},
        {MFVideoFormat_NV12, tp::PixelFormat::NV12, 1920, 1080, 30, 1},
        {MFVideoFormat_NV12, tp::PixelFormat::NV12, 1280, 720, 30, 1},
        {MFVideoFormat_RGB32, tp::PixelFormat::RGB32, 1920, 1080, 60, 1},
        {MFVideoFormat_RGB32, tp::PixelFormat::RGB32, 1920, 1080, 30, 1},
        {MFVideoFormat_RGB32, tp::PixelFormat::RGB32, 1280, 720, 30, 1},
    };
    return formats;
}

bool formatFromType(IMFMediaType* type, MediaFormat* out) {
    if (type == nullptr || out == nullptr) return false;
    GUID   subtype{};
    UINT32 width = 0, height = 0, num = 0, den = 0;
    if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) ||
        FAILED(::MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &width, &height)) ||
        FAILED(::MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &num, &den))) {
        return false;
    }
    for (const MediaFormat& f : offeredFormats()) {
        if (f.subtype == subtype && f.width == width && f.height == height && f.fpsNumerator == num &&
            f.fpsDenominator == den) {
            *out = f;
            return true;
        }
    }
    return false;
}

namespace {

// Draws the offline card into a top-down BGRA image with GDI. Empty on failure.
std::vector<std::uint8_t> drawOfflineCard(UINT32 width, UINT32 height) {
    std::vector<std::uint8_t> bgra;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = static_cast<LONG>(width);
    info.bmiHeader.biHeight = -static_cast<LONG>(height);  // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void*   bits = nullptr;
    HDC     dc = ::CreateCompatibleDC(nullptr);
    HBITMAP bitmap = dc ? ::CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (bitmap != nullptr && bits != nullptr) {
        HGDIOBJ oldBitmap = ::SelectObject(dc, bitmap);
        RECT    all{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        HBRUSH  background = ::CreateSolidBrush(RGB(16, 14, 24));
        ::FillRect(dc, &all, background);
        ::DeleteObject(background);
        ::SetBkMode(dc, TRANSPARENT);
        auto text = [&](const wchar_t* s, int size, int weight, COLORREF color, LONG top, LONG bottom) {
            HFONT font = ::CreateFontW(-size, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                       DEFAULT_PITCH, L"Segoe UI");
            HGDIOBJ old = ::SelectObject(dc, font);
            ::SetTextColor(dc, color);
            RECT r{0, top, static_cast<LONG>(width), bottom};
            ::DrawTextW(dc, s, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            ::SelectObject(dc, old);
            ::DeleteObject(font);
        };
        const LONG h = static_cast<LONG>(height);
        text(L"Danji Cam", static_cast<int>(height / 9), FW_BOLD, RGB(236, 232, 255), h / 3, h / 2);
        text(L"is not running", static_cast<int>(height / 26), FW_NORMAL, RGB(150, 144, 180), h / 2, h * 3 / 5);
        ::GdiFlush();
        const auto* p = static_cast<const std::uint8_t*>(bits);
        bgra.assign(p, p + static_cast<std::size_t>(width) * height * 4);
        ::SelectObject(dc, oldBitmap);
    }
    if (bitmap != nullptr) ::DeleteObject(bitmap);
    if (dc != nullptr) ::DeleteDC(dc);
    return bgra;
}

std::uint8_t clampByte(float v) { return static_cast<std::uint8_t>(std::clamp(v + 0.5f, 0.f, 255.f)); }

}  // namespace

void OfflineFrame::prepare(const MediaFormat& format) {
    const UINT32 w = format.width, h = format.height;
    std::vector<std::uint8_t> bgra = drawOfflineCard(w, h);
    if (bgra.empty()) bgra.assign(static_cast<std::size_t>(w) * h * 4, 16);  // GDI failed: plain dark frame
    for (std::size_t i = 3; i < bgra.size(); i += 4) bgra[i] = 255;
    if (format.pixelFormat == tp::PixelFormat::RGB32) {
        rowBytes_ = w * 4;
        rows_ = h;
        pixels_.resize(bgra.size());
        std::memcpy(pixels_.data(), bgra.data(), bgra.size());
        return;
    }
    // NV12, BT.709 limited range (what the app sends, so clients see one colour space).
    rowBytes_ = w;
    rows_ = h * 3 / 2;
    pixels_.assign(static_cast<std::size_t>(w) * rows_, std::byte{128});
    auto px = [&](UINT32 x, UINT32 y, int c) { return static_cast<float>(bgra[(static_cast<std::size_t>(y) * w + x) * 4 + c]); };
    for (UINT32 y = 0; y < h; ++y) {
        for (UINT32 x = 0; x < w; ++x) {
            const float luma = 0.2126f * px(x, y, 2) + 0.7152f * px(x, y, 1) + 0.0722f * px(x, y, 0);
            pixels_[static_cast<std::size_t>(y) * w + x] = std::byte{clampByte(16.f + luma * 219.f / 255.f)};
        }
    }
    std::byte* uv = pixels_.data() + static_cast<std::size_t>(w) * h;
    for (UINT32 y = 0; y < h; y += 2) {
        for (UINT32 x = 0; x < w; x += 2) {
            const float r = px(x, y, 2), g = px(x, y, 1), b = px(x, y, 0);
            const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            const std::size_t o = static_cast<std::size_t>(y / 2) * w + x;
            uv[o] = std::byte{clampByte(128.f + (b - luma) / 1.8556f * 224.f / 255.f)};
            uv[o + 1] = std::byte{clampByte(128.f + (r - luma) / 1.5748f * 224.f / 255.f)};
        }
    }
}

void OfflineFrame::copyTo(const FrameDestination& dst) const noexcept {
    if (pixels_.empty() || !destinationFits(dst, rows_, rowBytes_)) return;
    const std::byte* src = pixels_.data();
    std::byte*       out = dst.scanline0;
    for (UINT32 row = 0; row < rows_; ++row, src += rowBytes_, out += dst.pitch) std::memcpy(out, src, rowBytes_);
}

FramePacer::FramePacer() noexcept
    : timer_(::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)) {}

FramePacer::~FramePacer() {
    if (timer_ != nullptr) ::CloseHandle(timer_);
}

void FramePacer::waitUntil(LONGLONG deadline) const {
    const LONGLONG wait = deadline - ::MFGetSystemTime();
    if (wait <= 0) return;
    if (timer_ == nullptr) {
        ::Sleep(static_cast<DWORD>(wait / 10'000));
        return;
    }
    LARGE_INTEGER due;
    due.QuadPart = -wait;  // relative, 100 ns units
    if (::SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) ::WaitForSingleObject(timer_, 1000);
}

}  // namespace danji::vcam::source
