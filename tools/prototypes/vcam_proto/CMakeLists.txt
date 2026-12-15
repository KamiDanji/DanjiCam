# P3 / P4 prototype: native Windows 11 virtual camera (IMFVirtualCamera).
# Throwaway spike, see README.md. Not product code.

add_library(p4_proto_settings INTERFACE)
target_compile_definitions(p4_proto_settings INTERFACE
    NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE
    _WIN32_WINNT=0x0A00
    NTDDI_VERSION=0x0A00000C)   # Windows 11 22H2 (Q-02): exposes MFCreateVirtualCamera
target_link_libraries(p4_proto_settings INTERFACE danji_warnings)

# The media source DLL. Loaded by the Frame Server service, so it uses the
# static CRT and depends only on system DLLs.
add_library(danji_vcam_source SHARED
    source/module.cpp
    source/activator.cpp
    source/media_source.cpp
    source/media_stream.cpp
    source/diag.cpp
    source/transport_reader.cpp
    test_pattern.cpp
    source/danji_vcam_source.def)
target_include_directories(danji_vcam_source PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(danji_vcam_source PRIVATE P4_SOURCE_DLL)
target_link_libraries(danji_vcam_source PRIVATE p4_proto_settings mfplat mfuuid ole32 advapi32 dxgi)
set_property(TARGET danji_vcam_source PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Creates the "Danji Cam" virtual camera for the current user while it runs.
add_executable(danji_vcam_producer producer/main.cpp test_pattern.cpp)
target_include_directories(danji_vcam_producer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(danji_vcam_producer PRIVATE p4_proto_settings mfplat mfuuid mfsensorgroup ole32 advapi32)

# Opens "Danji Cam" like a camera app and measures format, rate and drops.
add_executable(danji_vcam_probe probe/main.cpp test_pattern.cpp)
target_include_directories(danji_vcam_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(danji_vcam_probe PRIVATE p4_proto_settings mfplat mf mfreadwrite mfuuid ole32)
