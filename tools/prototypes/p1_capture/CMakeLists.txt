# P1 prototype: Logitech Brio modes and MJPEG decode cost. Throwaway, see README.md.
find_package(libjpeg-turbo CONFIG REQUIRED)

add_executable(danji_capture_probe main.cpp)
target_compile_definitions(danji_capture_probe PRIVATE
    NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _WIN32_WINNT=0x0A00)
target_link_libraries(danji_capture_probe PRIVATE
    danji_warnings
    $<IF:$<TARGET_EXISTS:libjpeg-turbo::turbojpeg-static>,libjpeg-turbo::turbojpeg-static,libjpeg-turbo::turbojpeg>
    mfplat mf mfreadwrite mfuuid d3d11 dxgi ole32)
