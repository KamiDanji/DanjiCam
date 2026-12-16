// COM server plumbing: class factory, DllGetClassObject, registration, logging.
#include "source.h"

#include <danji/vcam/virtual_camera_ids.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace danji::vcam::source {

std::atomic<long> g_objects{0};

namespace {

std::atomic<long> g_locks{0};
HMODULE           g_module = nullptr;

CLSID sourceClsid() {
    CLSID clsid{};
    ::CLSIDFromString(kSourceClsid, &clsid);
    return clsid;
}

class ClassFactory final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IClassFactory> {
public:
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** object) override {
        if (object == nullptr) return E_POINTER;
        *object = nullptr;
        if (outer != nullptr) return CLASS_E_NOAGGREGATION;
        ComPtr<Activator> activator;
        HRESULT hr = Microsoft::WRL::MakeAndInitialize<Activator>(&activator);
        if (SUCCEEDED(hr)) hr = activator.CopyTo(riid, object);
        if (FAILED(hr)) log(L"CreateInstance failed: 0x%08X", hr);
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        lock ? ++g_locks : --g_locks;
        return S_OK;
    }

private:
    ObjectCounter counter_;
};

std::wstring clsidKey() { return std::wstring(L"Software\\Classes\\CLSID\\") + kSourceClsid; }

HRESULT setString(HKEY key, const wchar_t* name, const std::wstring& value) {
    return HRESULT_FROM_WIN32(::RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                                               static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))));
}

}  // namespace

void log(const wchar_t* format, ...) {
    wchar_t message[512];
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(message, _TRUNCATE, format, args);
    va_end(args);
    wchar_t line[600];
    swprintf_s(line, L"danjicam_vcam [%lu:%lu] %s", ::GetCurrentProcessId(), ::GetCurrentThreadId(), message);
    ::OutputDebugStringW(line);
    static const HANDLE eventSource = ::RegisterEventSourceW(nullptr, L"DanjiCam");
    if (eventSource != nullptr) {
        const wchar_t* strings[] = {line};
        ::ReportEventW(eventSource, EVENTLOG_INFORMATION_TYPE, 0, 1000, nullptr, 1, 0, strings, nullptr);
    }
}

}  // namespace danji::vcam::source

using namespace danji::vcam::source;

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        ::DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID* object) {
    if (object == nullptr) return E_POINTER;
    *object = nullptr;
    if (clsid != sourceClsid()) return CLASS_E_CLASSNOTAVAILABLE;
    ComPtr<ClassFactory> factory = Microsoft::WRL::Make<ClassFactory>();
    return factory ? factory.CopyTo(riid, object) : E_OUTOFMEMORY;
}

STDAPI DllCanUnloadNow() { return (g_objects.load() == 0 && g_locks.load() == 0) ? S_OK : S_FALSE; }

// HKLM\Software\Classes\CLSID\{...}: needs an elevated caller (tools/vcam/register.ps1).
// The Frame Server only reads machine-wide registrations.
STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH] = {};
    if (::GetModuleFileNameW(g_module, path, MAX_PATH) == 0) return HRESULT_FROM_WIN32(::GetLastError());
    HKEY clsid = nullptr;
    const LSTATUS status = ::RegCreateKeyExW(HKEY_LOCAL_MACHINE, clsidKey().c_str(), 0, nullptr, 0, KEY_WRITE,
                                             nullptr, &clsid, nullptr);
    if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
    HRESULT hr = setString(clsid, nullptr, L"Danji Cam virtual camera source");
    HKEY server = nullptr;
    if (SUCCEEDED(hr)) {
        hr = HRESULT_FROM_WIN32(
            ::RegCreateKeyExW(clsid, L"InprocServer32", 0, nullptr, 0, KEY_WRITE, nullptr, &server, nullptr));
    }
    if (SUCCEEDED(hr)) hr = setString(server, nullptr, path);
    if (SUCCEEDED(hr)) hr = setString(server, L"ThreadingModel", L"Both");
    if (server != nullptr) ::RegCloseKey(server);
    ::RegCloseKey(clsid);
    return hr;
}

STDAPI DllUnregisterServer() {
    const LSTATUS status = ::RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsidKey().c_str());
    return (status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND) ? S_OK : HRESULT_FROM_WIN32(status);
}
