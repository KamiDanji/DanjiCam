// Danji Cam — core vocabulary types shared by every subsystem.
// Contract header: see docs/api/core.md. No Windows or GPU dependencies.
#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <source_location>
#include <string>
#include <string_view>

namespace danji {

// Monotonic clock for all timing (QueryPerformanceCounter on MSVC).
// Wall-clock time must never be used for frame timing.
using Clock     = std::chrono::steady_clock;
using Timestamp = Clock::time_point;
using Duration  = Clock::duration;

// Strictly increasing per camera session; never reused within a process lifetime.
enum class FrameId : std::uint64_t {};

struct FrameRate {
    std::uint32_t numerator   = 0;
    std::uint32_t denominator = 1;

    [[nodiscard]] constexpr double fps() const noexcept {
        return denominator == 0 ? 0.0 : static_cast<double>(numerator) / denominator;
    }
    friend constexpr bool operator==(const FrameRate&, const FrameRate&) = default;
};

struct Size2D {
    std::uint32_t width  = 0;
    std::uint32_t height = 0;
    friend constexpr bool operator==(const Size2D&, const Size2D&) = default;
};

enum class ErrorCode : std::uint32_t {
    Unknown,
    InvalidArgument,
    NotFound,
    Unsupported,
    DeviceLost,       // GPU device removed / reset
    DeviceBusy,       // camera held by another application
    DeviceRemoved,    // camera unplugged
    Timeout,
    ResourceExhausted,
    Platform,         // OS API failure; see Error::platformCode
    Cancelled,
};

struct Error {
    ErrorCode            code = ErrorCode::Unknown;
    std::string          message;
    std::int64_t         platformCode = 0;  // e.g. HRESULT; 0 if not applicable
    std::source_location where = std::source_location::current();

    // Converts a failed HRESULT (ADR-0014). `context` says what was attempted;
    // the system message for `hr` is appended. DXGI device-removed/reset/hung map
    // to DeviceLost; E_OUTOFMEMORY, E_INVALIDARG and E_NOTIMPL map to
    // ResourceExhausted, InvalidArgument and Unsupported; the rest to Platform.
    // Takes int32_t so this header stays free of Windows headers.
    [[nodiscard]] static Error fromHResult(
        std::int32_t hr, std::string_view context,
        std::source_location where = std::source_location::current());
};

// Subsystem boundaries return Result<T>; exceptions never cross them (ADR-0014).
template <class T>
using Result = std::expected<T, Error>;

[[nodiscard]] inline std::unexpected<Error> makeError(
    ErrorCode code, std::string message, std::int64_t platformCode = 0,
    std::source_location where = std::source_location::current()) {
    return std::unexpected<Error>(Error{code, std::move(message), platformCode, where});
}

[[nodiscard]] inline std::unexpected<Error> makeHResultError(
    std::int32_t hr, std::string_view context,
    std::source_location where = std::source_location::current()) {
    return std::unexpected<Error>(Error::fromHResult(hr, context, where));
}

}  // namespace danji
