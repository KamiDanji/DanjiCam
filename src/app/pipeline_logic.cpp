// Danji Cam — pure helpers of the engine pipeline.
#include "pipeline_logic.h"

#include <windows.h>

#include <algorithm>

namespace danji::app::detail {

namespace {

bool sameSize(const capture::CameraMode& m, Size2D s) noexcept {
    return m.size.width == s.width && m.size.height == s.height;
}

}  // namespace

std::optional<capture::CameraMode> pickDefaultMode(const std::vector<capture::CameraMode>& modes,
                                                   const output::OutputFormat& output) {
    if (modes.empty()) return std::nullopt;
    const double rate = output.rate.fps();
    // Allow for 59.94 against 60.
    const auto fastEnough = [rate](const capture::CameraMode& m) { return m.rate.fps() >= rate * 0.99; };

    for (const auto& m : modes) {
        if (sameSize(m, output.size) && fastEnough(m)) return m;
    }
    for (const auto& m : modes) {
        if (sameSize(m, output.size)) return m;
    }
    const capture::CameraMode* best = nullptr;
    for (const auto& m : modes) {
        if (m.size.height > output.size.height) continue;
        if (best == nullptr || m.rate.fps() > best->rate.fps() ||
            (m.rate.fps() == best->rate.fps() && m.size.height > best->size.height)) {
            best = &m;
        }
    }
    return best != nullptr ? *best : modes.front();
}

std::optional<capture::CameraMode> findMode(const std::vector<capture::CameraMode>& modes,
                                            const capture::CameraMode& wanted) {
    const auto it = std::ranges::find_if(modes, [&](const capture::CameraMode& m) {
        return sameSize(m, wanted.size) && m.rate == wanted.rate;
    });
    return it != modes.end() ? std::optional{*it} : std::nullopt;
}

std::optional<capture::CameraMode> chooseMode(const std::vector<capture::CameraMode>& modes,
                                              const std::optional<capture::CameraMode>& wanted,
                                              const output::OutputFormat& output) {
    if (wanted) {
        if (auto match = findMode(modes, *wanted)) return match;
    }
    return pickDefaultMode(modes, output);
}

bool sameDevice(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) return false;
    return ::CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()),
                                  TRUE) == CSTR_EQUAL;
}

std::optional<capture::CameraDeviceInfo> pickDefaultCamera(const std::vector<capture::CameraDeviceInfo>& cameras) {
    if (cameras.empty()) return std::nullopt;
    const auto logitech = std::ranges::find_if(cameras, [](const auto& c) { return c.isLogitech(); });
    return logitech != cameras.end() ? *logitech : cameras.front();
}

HotkeyBinding defaultEmergencyHotkey() noexcept {
    return {.modifiers = MOD_CONTROL | MOD_ALT, .virtualKey = '0'};
}

std::string hotkeyDisplay(const HotkeyBinding& binding) {
    std::string text;
    if (binding.modifiers & MOD_CONTROL) text += "Ctrl+";
    if (binding.modifiers & MOD_ALT) text += "Alt+";
    if (binding.modifiers & MOD_SHIFT) text += "Shift+";
    if (binding.modifiers & MOD_WIN) text += "Win+";
    const auto vk = binding.virtualKey;
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
        text += static_cast<char>(vk);
    } else if (vk >= VK_F1 && vk <= VK_F24) {
        text += "F" + std::to_string(vk - VK_F1 + 1);
    } else {
        text += "VK" + std::to_string(vk);
    }
    return text;
}

std::string utf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                                        nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr,
                          nullptr);
    return out;
}

std::uint64_t droppedFrames(std::uint64_t delivered, std::uint64_t uploaded) noexcept {
    return delivered > uploaded ? delivered - uploaded : 0;
}

}  // namespace danji::app::detail
