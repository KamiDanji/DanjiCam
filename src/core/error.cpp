#include <danji/core/types.h>

#include <windows.h>

#include <format>
#include <string>

namespace danji {
namespace {

std::string toUtf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int length = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                             nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(length), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(),
                          length, nullptr, nullptr);
    return out;
}

std::string systemMessage(HRESULT hr) {
    wchar_t* buffer = nullptr;
    const DWORD length = ::FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, static_cast<DWORD>(hr), 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    if (length == 0 || buffer == nullptr) {
        return "unknown error";
    }
    std::wstring_view text(buffer, length);
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ' ||
                             text.back() == L'.')) {
        text.remove_suffix(1);
    }
    std::string result = toUtf8(text);
    ::LocalFree(buffer);
    return result;
}

ErrorCode classify(HRESULT hr) noexcept {
    switch (hr) {
        case DXGI_ERROR_DEVICE_REMOVED:
        case DXGI_ERROR_DEVICE_RESET:
        case DXGI_ERROR_DEVICE_HUNG:
        case DXGI_ERROR_DRIVER_INTERNAL_ERROR:
            return ErrorCode::DeviceLost;
        case E_OUTOFMEMORY:
            return ErrorCode::ResourceExhausted;
        case E_INVALIDARG:
            return ErrorCode::InvalidArgument;
        case E_NOTIMPL:
            return ErrorCode::Unsupported;
        default:
            return ErrorCode::Platform;
    }
}

}  // namespace

Error Error::fromHResult(std::int32_t hr, std::string_view context, std::source_location where) {
    const auto result = static_cast<HRESULT>(hr);
    return Error{
        .code = classify(result),
        .message = std::format("{}: {} (hr=0x{:08X})", context, systemMessage(result),
                               static_cast<std::uint32_t>(hr)),
        .platformCode = hr,
        .where = where,
    };
}

}  // namespace danji
