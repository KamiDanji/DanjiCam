# Developer tool, not shipped: runs the set-A cascade on an image (tools/models/README.md).
add_executable(danji_tracking_probe main.cpp)
target_link_libraries(danji_tracking_probe PRIVATE danji::tracking windowscodecs ole32)
target_include_directories(danji_tracking_probe PRIVATE ${PROJECT_SOURCE_DIR}/src/tracking)
danji_configure_executable(danji_tracking_probe)
danji_deploy_tracking_runtime(danji_tracking_probe)
