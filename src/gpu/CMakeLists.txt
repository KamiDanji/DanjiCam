danji_add_subsystem(gpu
    SOURCES
        color_converter.cpp
        gpu_device.cpp
        texture_pool.cpp
    DEPS
        core
    LINK
        d3d11
        dxgi
        dxguid)

# Shaders are compiled offline by fxc into bytecode headers (no d3dcompiler at runtime).
find_program(DANJI_FXC NAMES fxc REQUIRED)
set(gpu_shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(gpu_shader_src "${PROJECT_SOURCE_DIR}/resources/shaders/gpu/color.hlsl")
set(gpu_shader_headers "")
foreach(entry IN ITEMS VSFullscreen:vs_5_0 PSNv12ToRgb:ps_5_0 PSBlit:ps_5_0 PSRgbToY:ps_5_0 PSRgbToUV:ps_5_0
                       PSUnavailable:ps_5_0)
    string(REPLACE ":" ";" parts "${entry}")
    list(GET parts 0 name)
    list(GET parts 1 profile)
    set(header "${gpu_shader_dir}/color_${name}.h")
    add_custom_command(
        OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${gpu_shader_dir}"
        COMMAND "${DANJI_FXC}" /nologo /WX /T ${profile} /E ${name} /Vn k${name} /Fh "${header}"
                "$<IF:$<CONFIG:Debug>,/Od;/Zi,/O3>" "${gpu_shader_src}"
        DEPENDS "${gpu_shader_src}"
        COMMENT "FXC color.hlsl (${name})"
        COMMAND_EXPAND_LISTS
        VERBATIM)
    list(APPEND gpu_shader_headers "${header}")
endforeach()
target_sources(danji_gpu PRIVATE ${gpu_shader_headers})
target_include_directories(danji_gpu PRIVATE "${gpu_shader_dir}")
