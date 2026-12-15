// P4 prototype (throwaway): constants and logging shared by the virtual camera
// source DLL, the producer and the probe. Not product code (docs/RISKS_AND_PROTOTYPES.md).
#pragma once

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cwchar>

namespace p4 {

// CLSID of the prototype media source. Registered under HKLM by regsvr32.
// {2CEAB0D0-90EB-406B-AEF9-68A04E59F518}
inline constexpr GUID kSourceClsid = {
    0x2ceab0d0, 0x90eb, 0x406b, {0xae, 0xf9, 0x68, 0xa0, 0x4e, 0x59, 0xf5, 0x18}};
inline constexpr wchar_t kSourceClsidString[] = L"{2CEAB0D0-90EB-406B-AEF9-68A04E59F518}";
inline constexpr wchar_t kFriendlyName[] = L"Danji Cam";

// Set by the producer on the IMFVirtualCamera: its session id, so the source
// (session 0) knows which session namespace holds the transport.
// {8E0F1C2A-5B3D-4F6E-9A7B-1C2D3E4F5A6B}
inline constexpr GUID kProducerSessionAttribute = {
    0x8e0f1c2a, 0x5b3d, 0x4f6e, {0x9a, 0x7b, 0x1c, 0x2d, 0x3e, 0x4f, 0x5a, 0x6b}};

// Logs live in ProgramData. The source DLL runs inside the Frame Server service
// (LocalService) and writes its own file: Users may create files there, but a
// file created by the interactive user is read-only to LocalService.
inline constexpr wchar_t kLogDir[] = L"C:\\ProgramData\\DanjiCam\\prototypes";
#if defined(P4_SOURCE_DLL)
inline constexpr wchar_t kLogFile[] = L"C:\\ProgramData\\DanjiCam\\prototypes\\p4_vcam_source.log";
#else
inline constexpr wchar_t kLogFile[] = L"C:\\ProgramData\\DanjiCam\\prototypes\\p4_vcam.log";
#endif

// Appends one line "[pid:tid] [tag] message" to the shared log and the debugger.
inline void log(const wchar_t* tag, const wchar_t* format, ...) {
    wchar_t message[1024];
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(message, _TRUNCATE, format, args);
    va_end(args);

    SYSTEMTIME now;
    ::GetLocalTime(&now);
    wchar_t line[1200];
    swprintf_s(line, L"%02u:%02u:%02u.%03u [%lu:%lu] [%s] %s\r\n", now.wHour, now.wMinute,
               now.wSecond, now.wMilliseconds, ::GetCurrentProcessId(), ::GetCurrentThreadId(),
               tag, message);
    ::OutputDebugStringW(line);
#if defined(P4_SOURCE_DLL)
    // Inside the Frame Server host the file below cannot be written; the
    // Application event log can (readable unelevated: Get-WinEvent).
    static const HANDLE eventSource = ::RegisterEventSourceW(nullptr, L"DanjiCamProto");
    if (eventSource != nullptr) {
        const wchar_t* strings[] = {line};
        ::ReportEventW(eventSource, EVENTLOG_INFORMATION_TYPE, 0, 1000, nullptr, 1, 0, strings, nullptr);
    }
#endif

    const HANDLE file = ::CreateFileW(kLogFile, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        char utf8[2400];
        const int bytes = ::WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), nullptr, nullptr);
        if (bytes > 1) {
            DWORD written = 0;
            ::WriteFile(file, utf8, static_cast<DWORD>(bytes - 1), &written, nullptr);
        }
        ::CloseHandle(file);
    }
}

}  // namespace p4
