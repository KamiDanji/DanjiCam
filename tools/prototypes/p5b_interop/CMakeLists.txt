# P5b prototype: D3D11 -> inference EP without a CPU round trip. Throwaway, see README.md.
# The Windows ML C++ SDK (ONNX Runtime + DirectML, ADR-0006) comes from its NuGet
# package, pinned by hash. Only this prototype uses it; M2 adds it properly.
include(FetchContent)
FetchContent_Declare(danji_winml_sdk
    URL https://api.nuget.org/v3-flatcontainer/microsoft.windows.ai.machinelearning/2.6.93/microsoft.windows.ai.machinelearning.2.6.93.nupkg
    URL_HASH SHA256=219bd7862a617f63f95e598c1c7e3b7c21c1e0fa28bf54ff9e6484d72ff6eba6
    DOWNLOAD_NAME winml-2.6.93.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(danji_winml_sdk)
set(WINML "${danji_winml_sdk_SOURCE_DIR}")

add_executable(danji_inference_interop main.cpp)
target_compile_definitions(danji_inference_interop PRIVATE
    NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_include_directories(danji_inference_interop SYSTEM PRIVATE "${WINML}/include" "${WINML}/include/winml")
target_link_libraries(danji_inference_interop PRIVATE
    danji_warnings danji::gpu danji::core
    "${WINML}/lib/native/x64/onnxruntime.lib"
    "${WINML}/lib/native/x64/Microsoft.Windows.AI.MachineLearning.lib"
    d3d11 d3d12 dxgi d3dcompiler)
# The runtime DLLs must sit next to the exe: System32 has an older onnxruntime.dll.
foreach(dll onnxruntime.dll DirectML.dll Microsoft.Windows.AI.MachineLearning.dll)
    add_custom_command(TARGET danji_inference_interop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WINML}/runtimes/win-x64/native/${dll}"
                "$<TARGET_FILE_DIR:danji_inference_interop>")
endforeach()
