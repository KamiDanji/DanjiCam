# Danji Cam studio application: Qt composition root (ADR-0008).
# Qt comes from official binaries, located through CMAKE_PREFIX_PATH (ADR-0009).
find_package(Qt6 6.8 REQUIRED COMPONENTS Gui Qml Quick)
qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(danjicam WIN32
    main.cpp)

target_compile_definitions(danjicam PRIVATE
    DANJI_VERSION_STRING="${PROJECT_VERSION}")

target_link_libraries(danjicam PRIVATE
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    danji::app
    danji::gpu
    danji::ui
    danji_uiplugin)
danji_configure_executable(danjicam)

# Copy the Qt runtime next to the executable so it runs from the build tree.
if(TARGET Qt6::windeployqt)
    add_custom_command(TARGET danjicam POST_BUILD
        COMMAND Qt6::windeployqt
            --no-translations
            --no-compiler-runtime
            --no-system-d3d-compiler
            --qmldir "${PROJECT_SOURCE_DIR}/src/ui/qml"
            "$<TARGET_FILE:danjicam>"
        COMMENT "Deploying Qt runtime for danjicam"
        VERBATIM)
endif()

# Windows ML runtime and model set A next to the exe (M2, src/tracking).
danji_deploy_tracking_runtime(danjicam)
