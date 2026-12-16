# Virtual camera (M4, ADR-0005). danji_vcam: the frame transport, shared by the
# engine (writer, used by output's VirtualCameraSink) and the media source DLL
# (reader). Never -> gpu/app/ui.
danji_add_subsystem(vcam
    SOURCES
        transport_reader.cpp
        transport_writer.cpp
    DEPS
        core
    LINK
        advapi32)
