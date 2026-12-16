# Developer tool, not shipped: runs the tracking engine on every frame of a video
# clip and writes JSON lines (M2.7, P6; tools/models/README.md, Clips).
find_package(nlohmann_json CONFIG REQUIRED)
add_executable(danji_clip_eval main.cpp)
target_link_libraries(danji_clip_eval PRIVATE danji::tracking danji::gesture danji::gpu nlohmann_json::nlohmann_json
                      mfplat mfreadwrite mfuuid ole32)
danji_configure_executable(danji_clip_eval)
danji_deploy_tracking_runtime(danji_clip_eval)
