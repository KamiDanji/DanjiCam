# danji_vcam_tool (M4.5): status, remove and probe for the virtual camera.
add_executable(danji_vcam_tool main.cpp)
target_link_libraries(danji_vcam_tool PRIVATE danji::vcam mfplat mf mfreadwrite mfuuid ole32)
danji_configure_executable(danji_vcam_tool)
