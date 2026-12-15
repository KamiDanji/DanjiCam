// COM server plumbing: class factory, DllGetClassObject, registration.
#include "proto_shared.h"
#include "source/vcam_source.h"

#include <string>

namespace p4 {

std::atomic<long> g_objects{0};
std::atomic<long> g_locks{0};
HMODULE g_module = nullptr;

namespace {

class ClassFactory final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IClassFactory> {
public:
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** object) override {
        if (object == nullptr) return E_POINTER;
        *object = nullptr;
        if (outer != nullptr) return CLASS_E_NOAGGREGATION;
        wchar_t iid[64] = {};
        ::StringFromGUID2(riid, iid, 64);
        ComPtr<Activator> activator;
        HRESULT hr = Microsoft::WRL::MakeAndInitialize<Activator>(&activator);
        if (SUCCEEDED(hr)) hr = activator.CopyTo(riid, object);
        log(L"factory", L"CreateInstance(%s) hr=0x%08X", iid, hr);
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        if (lock) {
            ++g_locks;
        } else {
            --g_locks;
        }
        return S_OK;
    }

private:
    ObjectCounter counter_;
};

std::wstring clsidKey() { return std::wstring(L"Software\\Classes\\CLSID\\") + kSourceClsidString; }

HRESULT setString(HKEY key, const wchar_t* name, const std::wstring& value) {
    const LSTATUS status = ::RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                                            static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    return HRESULT_FROM_WIN32(status);
}

}  // namespace
}  // namespace p4

using namespace p4;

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
    if (clsid != kSourceClsid) return CLASS_E_CLASSNOTAVAILABLE;
    ComPtr<ClassFactory> factory = Microsoft::WRL::Make<ClassFactory>();
    return factory ? factory.CopyTo(riid, object) : E_OUTOFMEMORY;
}

STDAPI DllCanUnloadNow() {
    return (g_objects.load() == 0 && g_locks.load() == 0) ? S_OK : S_FALSE;
}

// Writes HKLM\Software\Classes\CLSID\{...}. Requires an elevated regsvr32: the
// Frame Server service only reads machine-wide registrations.
STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH] = {};
    if (::GetModuleFileNameW(g_module, path, MAX_PATH) == 0) {
        return HRESULT_FROM_WIN32(::GetLastError());
    }
    HKEY clsid = nullptr;
    LSTATUS status = ::RegCreateKeyExW(HKEY_LOCAL_MACHINE, clsidKey().c_str(), 0, nullptr, 0,
                                       KEY_WRITE, nullptr, &clsid, nullptr);
    if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
    HRESULT hr = setString(clsid, nullptr, L"Danji Cam P4 prototype media source");

    HKEY server = nullptr;
    if (SUCCEEDED(hr)) {
        hr = HRESULT_FROM_WIN32(::RegCreateKeyExW(clsid, L"InprocServer32", 0, nullptr, 0, KEY_WRITE,
                                                  nullptr, &server, nullptr));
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
