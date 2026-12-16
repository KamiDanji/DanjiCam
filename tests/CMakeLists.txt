find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

# danji_add_test(<target> <label> SOURCES ... LINK ...)
function(danji_add_test target label)
    cmake_parse_arguments(ARG "" "" "SOURCES;LINK" ${ARGN})
    add_executable(${target} ${ARG_SOURCES})
    target_link_libraries(${target} PRIVATE GTest::gtest_main ${ARG_LINK})
    danji_configure_executable(${target})
    gtest_discover_tests(${target}
        DISCOVERY_MODE PRE_TEST
        DISCOVERY_TIMEOUT 30   # first run of a fresh exe can be slow (AV scan)
        PROPERTIES LABELS ${label} TIMEOUT 60)
endfunction()

danji_add_test(danji_core_tests unit
    SOURCES
        unit/core/bounded_queue_test.cpp
        unit/core/latest_value_test.cpp
        unit/core/error_test.cpp
        unit/core/log_test.cpp
        unit/core/subscription_test.cpp
    LINK danji::core)

danji_add_test(danji_output_tests unit
    SOURCES unit/output/output_router_test.cpp
    LINK danji::output)

danji_add_test(danji_capture_tests unit
    SOURCES
        unit/capture/capture_logic_test.cpp
        unit/capture/synthetic_camera_test.cpp
    LINK danji::capture)
target_include_directories(danji_capture_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/capture)

# Real camera; each test skips itself when none is connected.
danji_add_test(danji_capture_hardware_tests hardware
    SOURCES hardware/capture/mf_camera_test.cpp
    LINK danji::capture)

# The real engine with tracking on the hardware GPU (synthetic camera only).
danji_add_test(danji_app_hardware_tests hardware
    SOURCES hardware/app/engine_tracking_test.cpp
    LINK danji::app)
danji_deploy_tracking_runtime(danji_app_hardware_tests)

danji_add_test(danji_output_hardware_tests hardware
    SOURCES hardware/output/camera_to_preview_test.cpp
    LINK danji::capture danji::output)

danji_add_test(danji_gpu_tests gpu
    SOURCES
        gpu/color_converter_test.cpp
        gpu/gpu_device_test.cpp
        gpu/texture_pool_test.cpp
    LINK danji::gpu)

danji_add_test(danji_output_gpu_tests gpu
    SOURCES
        gpu/output/output_engine_test.cpp
        gpu/output/output_steady_state_test.cpp
        gpu/output/processed_path_test.cpp
        gpu/output/virtual_camera_sink_test.cpp
    LINK danji::output)
target_include_directories(danji_output_gpu_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/vcam)  # the source's reader

danji_add_test(danji_vcam_tests unit
    SOURCES unit/vcam/transport_test.cpp
    LINK danji::vcam)
target_include_directories(danji_vcam_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/vcam)

# The media source DLL, loaded in-process (no registration needed).
danji_add_test(danji_vcam_source_tests unit
    SOURCES unit/vcam/source_test.cpp
    LINK danji::vcam mfplat mfuuid ole32)
add_dependencies(danji_vcam_source_tests danjicam_vcam)
target_compile_definitions(danji_vcam_source_tests PRIVATE
    DANJI_VCAM_DLL=L"$<TARGET_FILE:danjicam_vcam>")

find_package(nlohmann_json CONFIG REQUIRED)
danji_add_test(danji_gesture_tests unit
    SOURCES
        unit/gesture/fixture_test.cpp
        unit/gesture/gesture_test.cpp
    LINK danji::gesture nlohmann_json::nlohmann_json)
target_include_directories(danji_gesture_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/gesture)
target_compile_definitions(danji_gesture_tests PRIVATE
    DANJI_GESTURE_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures/gestures")

danji_add_test(danji_app_tests unit
    SOURCES unit/app/pipeline_logic_test.cpp
    LINK danji::app)
target_include_directories(danji_app_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/app)

# The real engine on WARP with the synthetic camera; real cameras are never opened.
danji_add_test(danji_app_gpu_tests gpu
    SOURCES gpu/app/engine_test.cpp
    LINK danji::app)

danji_add_test(danji_tracking_tests unit
    SOURCES
        unit/tracking/decoders_test.cpp
        unit/tracking/preprocess_math_test.cpp
        unit/tracking/smoothing_test.cpp
        unit/tracking/tracker_test.cpp
    LINK danji::tracking)
target_include_directories(danji_tracking_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/tracking)

# WARP preprocessing and every model on the CPU provider.
danji_add_test(danji_tracking_gpu_tests gpu
    SOURCES gpu/tracking/tracking_gpu_test.cpp
    LINK danji::tracking)
target_include_directories(danji_tracking_gpu_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/tracking)
danji_deploy_tracking_runtime(danji_tracking_gpu_tests)

# TensorRT-RTX and DirectML on the real GPU; each provider skips itself when unavailable.
danji_add_test(danji_tracking_hardware_tests hardware
    SOURCES
        hardware/tracking/inference_gpu_test.cpp
        hardware/tracking/tracking_engine_test.cpp
    LINK danji::tracking danji::gesture windowscodecs)
target_include_directories(danji_tracking_hardware_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/tracking)
# MediaPipe's test images are not committed (licence); tools/models/README.md, Parity, fetches them here.
target_compile_definitions(danji_tracking_hardware_tests PRIVATE
    DANJI_PARITY_IMAGES="${PROJECT_SOURCE_DIR}/out/parity/images")
danji_deploy_tracking_runtime(danji_tracking_hardware_tests)

# Its own executable: it replaces operator new to count the output thread's allocations.
danji_add_test(danji_tracking_steady_hardware_tests hardware
    SOURCES hardware/tracking/tracking_steady_state_test.cpp
    LINK danji::tracking danji::output windowscodecs)
target_include_directories(danji_tracking_steady_hardware_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/vcam)
target_compile_definitions(danji_tracking_steady_hardware_tests PRIVATE
    DANJI_PARITY_IMAGES="${PROJECT_SOURCE_DIR}/out/parity/images")
danji_deploy_tracking_runtime(danji_tracking_steady_hardware_tests)

danji_add_test(danji_compositor_gpu_tests gpu
    SOURCES
        gpu/compositor/compositor_test.cpp
    LINK danji::compositor)

danji_add_test(danji_vfx_unit_tests unit
    SOURCES
        unit/vfx/effect_registry_test.cpp
    LINK danji::vfx)

danji_add_test(danji_vfx_gpu_tests gpu
    SOURCES
        gpu/vfx/heart_particle_effect_test.cpp
        gpu/vfx/anime_effects_gpu_test.cpp
        gpu/vfx/asset_store_gpu_test.cpp
    LINK danji::vfx)

if(DANJI_BUILD_APP)
    danji_add_test(danji_ui_tests unit
        SOURCES
            unit/ui/studio_view_model_test.cpp
            unit/ui/shared_texture_consumer_test.cpp
        LINK danji::ui)
    add_custom_command(TARGET danji_ui_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:danji_ui_tests>
            $<TARGET_FILE_DIR:danji_ui_tests>
        COMMAND_EXPAND_LISTS)
endif()

# --- Header self-containment (M0.8): every public header compiles on its own. ---
file(GLOB_RECURSE danji_public_headers CONFIGURE_DEPENDS
    RELATIVE "${PROJECT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/include/danji/*.h")
set(header_check_sources "")
foreach(header IN LISTS danji_public_headers)
    string(MAKE_C_IDENTIFIER "${header}" stem)
    set(source "${CMAKE_CURRENT_BINARY_DIR}/header_check/${stem}.cpp")
    file(CONFIGURE OUTPUT "${source}" CONTENT "#include <${header}>\n")
    list(APPEND header_check_sources "${source}")
endforeach()
add_library(danji_header_check OBJECT ${header_check_sources})
target_link_libraries(danji_header_check PRIVATE danji::app danji::vcam danji_warnings)

# --- Lint checks (ADR-0011 banned APIs, ARCHITECTURE §3 dependency rule). ---
find_program(DANJI_PWSH NAMES pwsh powershell REQUIRED)
set(lint_dir "${PROJECT_SOURCE_DIR}/tools")
set(fixture_dir "${CMAKE_CURRENT_SOURCE_DIR}/lint/fixtures")

add_test(NAME lint.banned_apis
    COMMAND ${DANJI_PWSH} -NoProfile -File "${lint_dir}/check_banned_apis.ps1" -Root "${PROJECT_SOURCE_DIR}")
add_test(NAME lint.banned_apis_detects_violation
    COMMAND ${DANJI_PWSH} -NoProfile -File "${lint_dir}/check_banned_apis.ps1" -Root "${fixture_dir}/banned")
add_test(NAME lint.dependencies
    COMMAND ${DANJI_PWSH} -NoProfile -File "${lint_dir}/check_dependencies.ps1" -Root "${PROJECT_SOURCE_DIR}")
add_test(NAME lint.dependencies_detects_violation
    COMMAND ${DANJI_PWSH} -NoProfile -File "${lint_dir}/check_dependencies.ps1" -Root "${fixture_dir}/deps")

set_tests_properties(lint.banned_apis lint.banned_apis_detects_violation
                     lint.dependencies lint.dependencies_detects_violation
    PROPERTIES LABELS lint TIMEOUT 60)
set_tests_properties(lint.banned_apis_detects_violation lint.dependencies_detects_violation
    PROPERTIES WILL_FAIL TRUE)
