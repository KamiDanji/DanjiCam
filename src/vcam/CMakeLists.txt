# Virtual camera (M4, ADR-0005). danji_vcam: the frame transport, shared by the
# engine (writer, used by output's VirtualCameraSink) and the media source DLL
# (reader). Never -> gpu/app/ui.
danji_add_subsystem(vcam
    SOURCES
        transport_reader.cpp
        transport_writer.cpp
        virtual_camera.cpp
    DEPS
        core
    LINK
        advapi32
        mfplat
        mfsensorgroup
        ole32)

# danjicam_vcam.dll (M4.2): loaded by the Frame Server (a system service), so it
# uses the static C runtime (no VC++ redistributable needed there) and compiles the
# reader itself instead of linking danji_vcam / danji_core (built with /MD).
add_library(danjicam_vcam SHARED
    source/activator.cpp
    source/formats.cpp
    source/media_source.cpp
    source/media_stream.cpp
    source/module.cpp
    source/danjicam_vcam.def
    transport_reader.cpp)
set_target_properties(danjicam_vcam PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_include_directories(danjicam_vcam PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_compile_definitions(danjicam_vcam PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_link_libraries(danjicam_vcam PRIVATE danji_warnings mfplat mfuuid mf ole32 advapi32 gdi32 user32)
