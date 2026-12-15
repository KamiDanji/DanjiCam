// Danji Cam — HLSL shader compilation helper implementation.
#include "shader_compiler.h"

#include <d3dcompiler.h>

#include <string>

namespace danji::vfx {

Result<Microsoft::WRL::ComPtr<ID3DBlob>> compileHlsl(std::string_view source,
                                                     std::string_view sourceName,
                                                     std::string_view entryPoint,
                                                     std::string_view target) {
    if (source.empty() || entryPoint.empty() || target.empty()) {
        return makeError(ErrorCode::InvalidArgument,
                         "HLSL source, entry point, and target must be non-empty");
    }

    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#ifndef NDEBUG
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    const std::string nameStr(sourceName);
    const std::string entryStr(entryPoint);
    const std::string targetStr(target);

    Microsoft::WRL::ComPtr<ID3DBlob> bytecode;
    Microsoft::WRL::ComPtr<ID3DBlob> errors;
    const HRESULT hr =
        D3DCompile(source.data(), source.size(), nameStr.c_str(), nullptr, nullptr,
                   entryStr.c_str(), targetStr.c_str(), flags, 0, &bytecode, &errors);
    if (FAILED(hr)) {
        std::string msg = "HLSL compile failed (" + nameStr + ":" + entryStr + ")";
        if (errors && errors->GetBufferPointer() != nullptr && errors->GetBufferSize() > 0) {
            msg += ": ";
            msg.append(static_cast<const char*>(errors->GetBufferPointer()),
                       errors->GetBufferSize());
        }
        return makeError(ErrorCode::Platform, std::move(msg), static_cast<std::int64_t>(hr));
    }

    return bytecode;
}

}  // namespace danji::vfx
