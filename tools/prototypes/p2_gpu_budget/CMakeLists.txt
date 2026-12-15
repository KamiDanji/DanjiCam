# P2 prototype: D3D11 pipeline budget at 1080p60. Throwaway, see README.md.
add_executable(danji_gpu_budget main.cpp)
target_compile_definitions(danji_gpu_budget PRIVATE
    NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
    P2_SHADER_PATH="${CMAKE_CURRENT_SOURCE_DIR}/pipeline.hlsl")
target_link_libraries(danji_gpu_budget PRIVATE danji_warnings danji::gpu danji::core d3d11 d3dcompiler)
