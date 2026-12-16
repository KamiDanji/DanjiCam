# Tracking (M2): Windows ML inference (ADR-0006) and model set A (docs/M2_PLAN.md).
# Windows ML and the models are fetched pinned by SHA-256 and stay private to this
# target. Their DLLs are delay-loaded, so an app without them still starts and
# tracking reports itself unavailable.
include(FetchContent)

FetchContent_Declare(danji_winml_sdk
    URL https://api.nuget.org/v3-flatcontainer/microsoft.windows.ai.machinelearning/2.6.93/microsoft.windows.ai.machinelearning.2.6.93.nupkg
    URL_HASH SHA256=219bd7862a617f63f95e598c1c7e3b7c21c1e0fa28bf54ff9e6484d72ff6eba6
    DOWNLOAD_NAME winml-2.6.93.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(danji_models
    URL https://github.com/KamiDanji/DanjiCam/releases/download/models-v1/danji-models-v1.zip
    URL_HASH SHA256=8769cf9a573da0d01370a879627ee6f5ec70163023c1893aba35d0a447a0d965
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(danji_winml_sdk danji_models)

set(winml "${danji_winml_sdk_SOURCE_DIR}")
set_property(GLOBAL PROPERTY DANJI_WINML_RUNTIME_DIR "${winml}/runtimes/win-x64/native")
set_property(GLOBAL PROPERTY DANJI_MODELS_DIR "${danji_models_SOURCE_DIR}")

danji_add_subsystem(tracking
    SOURCES
        detection.cpp
        inference_runtime.cpp
        landmarks.cpp
        matte.cpp
        preprocess.cpp
        roi.cpp
        tracker.cpp
        tracking_engine.cpp
    DEPS
        gpu
    LINK
        d3d12
        delayimp
        shell32
        ole32)
target_include_directories(danji_tracking SYSTEM PRIVATE "${winml}/include" "${winml}/include/winml")
# The ORT C++ header would otherwise fetch the API at static init, before the
# runtime is loaded from the app folder (loadInferenceLibraries).
target_compile_definitions(danji_tracking PRIVATE ORT_API_MANUAL_INIT)
target_link_libraries(danji_tracking PRIVATE
    "${winml}/lib/native/x64/onnxruntime.lib"
    "${winml}/lib/native/x64/Microsoft.Windows.AI.MachineLearning.lib")
# Delay-loaded: a missing runtime is reported as an error, not a failed process start.
target_link_options(danji_tracking INTERFACE
    "/DELAYLOAD:onnxruntime.dll"
    "/DELAYLOAD:Microsoft.Windows.AI.MachineLearning.dll")

# Shaders, compiled offline by fxc (as in src/gpu): file:entry:profile.
set(tracking_shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(tracking_shader_headers "")
foreach(entry IN ITEMS preprocess:CSPreprocess:cs_5_0 matte:VSFullscreen:vs_5_0 matte:PSMatte:ps_5_0)
    string(REPLACE ":" ";" parts "${entry}")
    list(GET parts 0 file)
    list(GET parts 1 name)
    list(GET parts 2 profile)
    set(src "${PROJECT_SOURCE_DIR}/resources/shaders/tracking/${file}.hlsl")
    set(header "${tracking_shader_dir}/${file}_${name}.h")
    add_custom_command(
        OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${tracking_shader_dir}"
        COMMAND "${DANJI_FXC}" /nologo /WX /T ${profile} /E ${name} /Vn k${name} /Fh "${header}"
                "$<IF:$<CONFIG:Debug>,/Od;/Zi,/O3>" "${src}"
        DEPENDS "${src}"
        COMMENT "FXC ${file}.hlsl (${name})"
        COMMAND_EXPAND_LISTS
        VERBATIM)
    list(APPEND tracking_shader_headers "${header}")
endforeach()
add_custom_target(danji_tracking_shaders DEPENDS ${tracking_shader_headers})
add_dependencies(danji_tracking danji_tracking_shaders)
target_include_directories(danji_tracking PRIVATE "${tracking_shader_dir}")

# Copies the Windows ML runtime DLLs next to `target` and the models into
# <exe dir>/models. System32 has an older onnxruntime.dll, so the copies must win.
function(danji_deploy_tracking_runtime target)
    get_property(runtime_dir GLOBAL PROPERTY DANJI_WINML_RUNTIME_DIR)
    get_property(models_dir GLOBAL PROPERTY DANJI_MODELS_DIR)
    foreach(dll onnxruntime.dll onnxruntime_providers_shared.dll DirectML.dll Microsoft.Windows.AI.MachineLearning.dll)
        if(EXISTS "${runtime_dir}/${dll}")
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${runtime_dir}/${dll}" "$<TARGET_FILE_DIR:${target}>"
                VERBATIM)
        endif()
    endforeach()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different "${models_dir}" "$<TARGET_FILE_DIR:${target}>/models"
        VERBATIM)
endfunction()
