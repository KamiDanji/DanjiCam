// P4 prototype (throwaway): creates the "Danji Cam" virtual camera for the
// current user and keeps it alive until Enter is pressed (or --seconds N elapses).
#include "proto_shared.h"

#include <mfapi.h>
#include <mfvirtualcamera.h>
#include <sddl.h>
#include <wrl/client.h>

#include <cstdio>
#include <cwchar>
#include <iostream>
#include <string>

using Microsoft::WRL::ComPtr;

namespace {

// Best effort: widen the log folder ACL (fails harmlessly if an elevated
// process created the folder; the source then writes its own log file).
void prepareLogFolder() {
    ::CreateDirectoryW(L"C:\\ProgramData\\DanjiCam", nullptr);
    ::CreateDirectoryW(p4::kLogDir, nullptr);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (::ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;LS)(A;OICI;FA;;;BU)", SDDL_REVISION_1,
            &sd, nullptr)) {
        if (!::SetFileSecurityW(p4::kLogDir, DACL_SECURITY_INFORMATION, sd)) {
            std::wprintf(L"warning: could not set the log folder ACL (error %lu)\n", ::GetLastError());
        }
        ::LocalFree(sd);
    }
}

std::wstring registeredDllPath() {
    const std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + p4::kSourceClsidString +
                             L"\\InprocServer32";
    wchar_t value[MAX_PATH] = {};
    DWORD size = sizeof(value);
    if (::RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, value, &size) !=
        ERROR_SUCCESS) {
        return {};
    }
    return value;
}

int fail(const wchar_t* what, HRESULT hr) {
    std::wprintf(L"FAILED: %s (hr=0x%08X)\n", what, static_cast<unsigned>(hr));
    p4::log(L"producer", L"FAILED: %s hr=0x%08X", what, hr);
    return 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    int seconds = 0;  // 0 = until Enter
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--seconds") == 0 && i + 1 < argc) {
            seconds = _wtoi(argv[++i]);
        }
    }

    prepareLogFolder();
    p4::log(L"producer", L"starting");

    const std::wstring dll = registeredDllPath();
    if (dll.empty()) {
        std::wprintf(L"The media source is not registered. From an Administrator terminal run:\n"
                     L"  regsvr32 <build>\\tools\\prototypes\\p4_vcam\\danji_vcam_source.dll\n");
        return 2;
    }
    std::wprintf(L"Registered source: %s\n", dll.c_str());

    if (HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED); FAILED(hr)) return fail(L"CoInitializeEx", hr);
    if (HRESULT hr = ::MFStartup(MF_VERSION); FAILED(hr)) return fail(L"MFStartup", hr);

    BOOL supported = FALSE;
    HRESULT hr = ::MFIsVirtualCameraTypeSupported(MFVirtualCameraType_SoftwareCameraSource, &supported);
    if (FAILED(hr) || !supported) return fail(L"virtual cameras are not supported on this OS", hr);

    ComPtr<IMFVirtualCamera> camera;
    hr = ::MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_Session,
                                 MFVirtualCameraAccess_CurrentUser, p4::kFriendlyName,
                                 p4::kSourceClsidString, nullptr, 0, &camera);
    if (FAILED(hr)) return fail(L"MFCreateVirtualCamera", hr);

    hr = camera->Start(nullptr);
    if (FAILED(hr)) return fail(L"IMFVirtualCamera::Start", hr);
    p4::log(L"producer", L"virtual camera started");

    if (seconds > 0) {
        std::wprintf(L"\"%s\" is available for %d s.\n", p4::kFriendlyName, seconds);
        ::Sleep(static_cast<DWORD>(seconds) * 1000);
    } else {
        std::wprintf(L"\"%s\" is available. Press Enter to remove it.\n", p4::kFriendlyName);
        std::wstring line;
        std::getline(std::wcin, line);
    }

    const HRESULT stopHr = camera->Stop();
    const HRESULT removeHr = camera->Remove();
    const HRESULT shutdownHr = camera->Shutdown();
    p4::log(L"producer", L"stop=0x%08X remove=0x%08X shutdown=0x%08X", stopHr, removeHr, shutdownHr);
    std::wprintf(L"Removed (stop=0x%08X remove=0x%08X shutdown=0x%08X)\n", static_cast<unsigned>(stopHr),
                 static_cast<unsigned>(removeHr), static_cast<unsigned>(shutdownHr));

    camera.Reset();
    ::MFShutdown();
    ::CoUninitialize();
    return 0;
}
