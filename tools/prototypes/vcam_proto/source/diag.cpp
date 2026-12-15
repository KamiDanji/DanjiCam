// P3 step 1 (throwaway): what can the media source reach from inside the Frame
// Server host? Logs the host identity and tries each transport candidate once.
#include "proto_shared.h"
#include "source/vcam_source.h"

#include <sddl.h>

#include <string>

namespace p4 {
namespace {

std::wstring sidString(PSID sid) {
    LPWSTR text = nullptr;
    if (sid == nullptr || !::ConvertSidToStringSidW(sid, &text)) return L"?";
    std::wstring result = text;
    ::LocalFree(text);
    return result;
}

void describeToken(const wchar_t* label, HANDLE token) {
    BYTE buffer[512];
    DWORD size = 0;
    std::wstring user = L"?";
    if (::GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size)) {
        user = sidString(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid);
    }
    DWORD integrity = 0;
    if (::GetTokenInformation(token, TokenIntegrityLevel, buffer, sizeof(buffer), &size)) {
        const auto* label_ = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buffer);
        integrity = *::GetSidSubAuthority(label_->Label.Sid,
                                          *::GetSidSubAuthorityCount(label_->Label.Sid) - 1);
    }
    DWORD appContainer = 0;
    ::GetTokenInformation(token, TokenIsAppContainer, &appContainer, sizeof(appContainer), &size);
    DWORD session = 0;
    ::GetTokenInformation(token, TokenSessionId, &session, sizeof(session), &size);
    const BOOL restricted = ::IsTokenRestricted(token);

    bool globalPrivilege = false;
    LUID luid{};
    if (::LookupPrivilegeValueW(nullptr, SE_CREATE_GLOBAL_NAME, &luid)) {
        PRIVILEGE_SET set{1, PRIVILEGE_SET_ALL_NECESSARY, {{luid, 0}}};
        BOOL has = FALSE;
        HANDLE checkToken = nullptr;
        if (::DuplicateToken(token, SecurityIdentification, &checkToken)) {
            ::PrivilegeCheck(checkToken, &set, &has);
            ::CloseHandle(checkToken);
        }
        globalPrivilege = has != FALSE;
    }
    log(L"diag", L"%s token: user=%s integrity=0x%04X appcontainer=%lu restricted=%d session=%lu SeCreateGlobal=%d",
        label, user.c_str(), integrity, appContainer, restricted, session, globalPrivilege);
}

// Everyone-ish access for the experiment: SYSTEM, LocalService, interactive
// users, all app containers; low integrity may write.
constexpr wchar_t kOpenSddl[] = L"D:(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;IU)(A;;GA;;;AC)(A;;GA;;;WD)S:(ML;;NW;;;LW)";

HANDLE g_globalSection = nullptr;  // kept alive so the producer can open it

}  // namespace

void runSandboxDiagnostics() {
    static std::atomic<bool> once{false};
    if (once.exchange(true)) return;

    wchar_t image[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, image, MAX_PATH);
    DWORD session = 0;
    ::ProcessIdToSessionId(::GetCurrentProcessId(), &session);
    log(L"diag", L"host=%s pid=%lu session=%lu", image, ::GetCurrentProcessId(), session);

    HANDLE token = nullptr;
    if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &token)) {
        describeToken(L"process", token);
        ::CloseHandle(token);
    }
    if (::OpenThreadToken(::GetCurrentThread(), TOKEN_QUERY | TOKEN_DUPLICATE, TRUE, &token)) {
        describeToken(L"thread(impersonating)", token);
        ::CloseHandle(token);
    } else {
        log(L"diag", L"thread token: none (error %lu)", ::GetLastError());
    }

    // (a) The file-system write that failed in P4.
    const HANDLE file = ::CreateFileW(L"C:\\ProgramData\\DanjiCam\\prototypes\\diag_write.tmp", GENERIC_WRITE,
                                      0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    log(L"diag", L"(a) ProgramData file create: %s (error %lu)", file != INVALID_HANDLE_VALUE ? L"OK" : L"FAILED",
        file != INVALID_HANDLE_VALUE ? 0UL : ::GetLastError());
    if (file != INVALID_HANDLE_VALUE) ::CloseHandle(file);

    // (b) Source creates a Global\ section (needs SeCreateGlobalPrivilege).
    PSECURITY_DESCRIPTOR sd = nullptr;
    ::ConvertStringSecurityDescriptorToSecurityDescriptorW(kOpenSddl, SDDL_REVISION_1, &sd, nullptr);
    SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
    g_globalSection = ::CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, 4096,
                                           L"Global\\DanjiCamProtoDiag");
    const DWORD globalError = ::GetLastError();
    log(L"diag", L"(b) create Global\\DanjiCamProtoDiag: %s (error %lu)",
        g_globalSection ? L"OK" : L"FAILED", g_globalSection ? 0UL : globalError);
    if (g_globalSection) {
        if (auto* view = static_cast<wchar_t*>(::MapViewOfFile(g_globalSection, FILE_MAP_WRITE, 0, 0, 0))) {
            swprintf_s(view, 2048, L"hello from pid %lu session %lu (%s)", ::GetCurrentProcessId(), session, image);
            ::UnmapViewOfFile(view);
        }
    }
    ::LocalFree(sd);

    // (c) Open a section the producer created in the user's session namespace.
    const DWORD console = ::WTSGetActiveConsoleSessionId();
    wchar_t name[128];
    swprintf_s(name, L"Session\\%lu\\DanjiCamProtoLocal", console);
    HANDLE local = ::OpenFileMappingW(FILE_MAP_READ, FALSE, name);
    DWORD producerPid = 0;
    if (local) {
        if (auto* view = static_cast<const DWORD*>(::MapViewOfFile(local, FILE_MAP_READ, 0, 0, 0))) {
            producerPid = view[0];
            ::UnmapViewOfFile(view);
        }
        ::CloseHandle(local);
    }
    log(L"diag", L"(c) open %s: %s (error %lu) producerPid=%lu", name, local ? L"OK" : L"FAILED",
        local ? 0UL : ::GetLastError(), producerPid);

    // (d) Duplicate-handle path for shared GPU textures: can we open the producer process?
    if (producerPid != 0) {
        HANDLE process = ::OpenProcess(PROCESS_DUP_HANDLE, FALSE, producerPid);
        log(L"diag", L"(d) OpenProcess(producer, DUP_HANDLE): %s (error %lu)", process ? L"OK" : L"FAILED",
            process ? 0UL : ::GetLastError());
        if (process) ::CloseHandle(process);
    }
}

}  // namespace p4
