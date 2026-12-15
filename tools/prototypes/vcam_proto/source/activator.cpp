#include "proto_shared.h"
#include "source/vcam_source.h"

namespace p4 {

HRESULT Activator::RuntimeClassInitialize() {
    log(L"activator", L"created");
    runSandboxDiagnostics();
    return ::MFCreateAttributes(&a_, 4);
}

STDMETHODIMP Activator::ActivateObject(REFIID riid, void** object) {
    if (object == nullptr) {
        return E_POINTER;
    }
    *object = nullptr;
    std::lock_guard lock(mutex_);
    if (!source_) {
        HRESULT hr = Microsoft::WRL::MakeAndInitialize<MediaSource>(&source_, a_.Get());
        log(L"activator", L"ActivateObject: create source hr=0x%08X", hr);
        if (FAILED(hr)) {
            return hr;
        }
    }
    return source_.CopyTo(riid, object);
}

STDMETHODIMP Activator::ShutdownObject() {
    std::lock_guard lock(mutex_);
    log(L"activator", L"ShutdownObject");
    if (source_) {
        source_->Shutdown();
        source_.Reset();
    }
    return S_OK;
}

STDMETHODIMP Activator::DetachObject() {
    std::lock_guard lock(mutex_);
    log(L"activator", L"DetachObject");
    source_.Reset();
    return S_OK;
}

}  // namespace p4
