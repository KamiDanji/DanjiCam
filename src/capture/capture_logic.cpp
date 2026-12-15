#include "capture_logic.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwctype>

namespace danji::capture::detail {

int encodingRank(CameraEncoding e) noexcept {
    switch (e) {
        case CameraEncoding::NV12: return 3;
        case CameraEncoding::YUY2: return 2;
        case CameraEncoding::MJPEG: return 1;
        case CameraEncoding::Other: return 0;
    }
    return 0;
}

namespace {

bool sameRate(FrameRate a, FrameRate b) noexcept {
    const double fa = a.fps(), fb = b.fps();
    return fa > 0 && fb > 0 && std::abs(fa - fb) <= 0.005 * std::max(fa, fb);
}

bool usable(const NativeType& t) noexcept {
    return t.size.width > 0 && t.size.height > 0 && t.rate.fps() > 0 && t.encoding != CameraEncoding::Other;
}

}  // namespace

std::vector<CameraMode> collapseModes(std::span<const NativeType> types) {
    std::vector<CameraMode> modes;
    for (const NativeType& t : types) {
        if (!usable(t)) continue;
        auto it = std::ranges::find_if(modes, [&](const CameraMode& m) {
            return m.size == t.size && sameRate(m.rate, t.rate);
        });
        if (it == modes.end()) {
            modes.push_back({t.size, t.rate, t.encoding});
        } else if (encodingRank(t.encoding) > encodingRank(it->encoding)) {
            it->encoding = t.encoding;
        }
    }
    std::ranges::sort(modes, [](const CameraMode& a, const CameraMode& b) {
        const auto pa = std::uint64_t{a.size.width} * a.size.height;
        const auto pb = std::uint64_t{b.size.width} * b.size.height;
        if (pa != pb) return pa > pb;
        return a.rate.fps() > b.rate.fps();
    });
    return modes;
}

std::optional<std::size_t> pickNativeType(std::span<const NativeType> types, const CameraMode& mode) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < types.size(); ++i) {
        const NativeType& t = types[i];
        if (!usable(t) || t.size != mode.size || !sameRate(t.rate, mode.rate)) continue;
        if (!best || encodingRank(t.encoding) > encodingRank(types[*best].encoding)) best = i;
    }
    return best;
}

int frameRateExposure(FrameRate rate) noexcept {
    const double fps = rate.fps();
    if (fps <= 0) return 0;
    return static_cast<int>(std::floor(std::log2(1.0 / fps)));
}

float meanLuma(const std::byte* y, std::uint32_t pitch, Size2D size) noexcept {
    constexpr std::uint32_t kColumns = 32, kRows = 18;
    if (y == nullptr || size.width == 0 || size.height == 0) return 0.f;
    std::uint32_t sum = 0;
    for (std::uint32_t r = 0; r < kRows; ++r) {
        const std::byte* row = y + static_cast<std::size_t>(pitch) * ((2 * r + 1) * size.height / (2 * kRows));
        for (std::uint32_t c = 0; c < kColumns; ++c) {
            sum += std::to_integer<std::uint32_t>(row[(2 * c + 1) * size.width / (2 * kColumns)]);
        }
    }
    return static_cast<float>(sum) / (kColumns * kRows);
}

std::optional<ExposureSetting> autoExposureStep(ExposureSetting current, const ExposureLimits& limits,
                                                float meanLuma, float target) noexcept {
    const float ratio = target / std::max(meanLuma, 1.f);  // > 1: too dark
    if (ratio > 0.85f && ratio < 1.18f) return std::nullopt;
    // Gain steps scale with the error: 1/16 of the range per doubling, at least 1.
    const long span = limits.gainMax - limits.gainMin;
    const double doublings = std::min(4.0, std::abs(std::log2(static_cast<double>(ratio))));
    const long gainStep = std::max(1L, std::lround(static_cast<double>(span) / 16.0 * std::max(1.0, doublings * 2.0)));

    ExposureSetting next = current;
    if (ratio > 1.f) {
        if (current.exposure < limits.exposureMax) {
            next.exposure = current.exposure + 1;
        } else if (current.gain < limits.gainMax) {
            next.gain = std::min(limits.gainMax, current.gain + gainStep);
        }
    } else {
        if (current.gain > limits.gainMin) {
            next.gain = std::max(limits.gainMin, current.gain - gainStep);
        } else if (current.exposure > limits.exposureMin) {
            next.exposure = current.exposure - 1;
        }
    }
    if (next == current) return std::nullopt;
    return next;
}

namespace {

std::uint16_t hexAfter(std::wstring_view lower, std::wstring_view key) noexcept {
    const auto pos = lower.find(key);
    if (pos == std::wstring_view::npos || pos + key.size() + 4 > lower.size()) return 0;
    std::uint16_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const wchar_t c = lower[pos + key.size() + i];
        int digit = 0;
        if (c >= L'0' && c <= L'9') digit = c - L'0';
        else if (c >= L'a' && c <= L'f') digit = c - L'a' + 10;
        else return 0;
        value = static_cast<std::uint16_t>(value * 16 + digit);
    }
    return value;
}

}  // namespace

UsbIds parseUsbIds(std::wstring_view symbolicLink) noexcept {
    // Symbolic links are short (~150 chars); a fixed buffer keeps this allocation-free.
    std::array<wchar_t, 512> lower{};
    const std::size_t n = std::min(symbolicLink.size(), lower.size());
    for (std::size_t i = 0; i < n; ++i) lower[i] = static_cast<wchar_t>(std::towlower(symbolicLink[i]));
    const std::wstring_view view(lower.data(), n);
    return {hexAfter(view, L"vid_"), hexAfter(view, L"pid_")};
}

Timestamp fromMfTime(long long hundredNs) noexcept {
    return Timestamp{std::chrono::duration_cast<Clock::duration>(std::chrono::nanoseconds{hundredNs * 100})};
}

void FrameRateMeter::record(Timestamp arrival) noexcept {
    arrivals_[head_] = arrival;
    head_ = (head_ + 1) % kSlots;
    count_ = std::min(count_ + 1, kSlots);
    // Count the frames that arrived within the last second.
    const Timestamp since = arrival - std::chrono::seconds{1};
    std::size_t inWindow = 0;
    Timestamp   oldest = arrival;
    for (std::size_t k = 0; k < count_; ++k) {
        const Timestamp t = arrivals_[(head_ + kSlots - 1 - k) % kSlots];
        if (t <= since) break;
        ++inWindow;
        oldest = t;
    }
    // Over a full second use the count; early on, extrapolate from the spacing.
    float fps = 0.f;
    if (count_ > inWindow) {
        fps = static_cast<float>(inWindow);
    } else if (inWindow >= 2) {
        const double span = std::chrono::duration<double>(arrival - oldest).count();
        fps = span > 0 ? static_cast<float>((inWindow - 1) / span) : 0.f;
    }
    fps_.store(fps, std::memory_order_relaxed);
}

void FrameRateMeter::reset() noexcept {
    head_ = 0;
    count_ = 0;
    fps_.store(0.f, std::memory_order_relaxed);
}

}  // namespace danji::capture::detail
