danji_add_subsystem(compositor
    SOURCES
        compositor.cpp
    DEPS
        vfx
    LINK
        d3d11)

# Shaders compiled offline by fxc into bytecode headers (as in src/gpu).
set(compositor_shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(compositor_shader_src "${PROJECT_SOURCE_DIR}/resources/shaders/compositor/blend.hlsl")
set(compositor_shader_headers "")
foreach(entry IN ITEMS VSFullscreen:vs_5_0 PSBlend:ps_5_0 PSDisappear:ps_5_0)
    string(REPLACE ":" ";" parts "${entry}")
    list(GET parts 0 name)
    list(GET parts 1 profile)
    set(header "${compositor_shader_dir}/blend_${name}.h")
    add_custom_command(
        OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${compositor_shader_dir}"
        COMMAND "${DANJI_FXC}" /nologo /WX /T ${profile} /E ${name} /Vn k${name} /Fh "${header}"
                "$<IF:$<CONFIG:Debug>,/Od;/Zi,/O3>" "${compositor_shader_src}"
        DEPENDS "${compositor_shader_src}"
        COMMENT "FXC blend.hlsl (${name})"
        COMMAND_EXPAND_LISTS
        VERBATIM)
    list(APPEND compositor_shader_headers "${header}")
endforeach()
target_sources(danji_compositor PRIVATE ${compositor_shader_headers})
target_include_directories(danji_compositor PRIVATE "${compositor_shader_dir}")
