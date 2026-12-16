# Danji Cam — Qt 6 Quick Studio UI (FR-03, FR-13, ADR-0008). Owner: Antigravity.
find_package(Qt6 6.8 REQUIRED COMPONENTS Gui Qml Quick)
find_package(nlohmann_json CONFIG REQUIRED)
qt_policy(SET QTP0004 NEW)

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_library(danji_ui STATIC
    d3d11_shared_preview_item.h
    d3d11_shared_preview_item.cpp
    preset_store.h
    preset_store.cpp
    shared_texture_consumer.h
    shared_texture_consumer.cpp
    studio_view_model.h
    studio_view_model.cpp
    synthetic_engine_controller.h
    synthetic_engine_controller.cpp
    synthetic_preview_item.h
    synthetic_preview_item.cpp
    ui_registration.h
    ui_registration.cpp)

set_target_properties(danji_ui PROPERTIES AUTOMOC ON)

qt_add_qml_module(danji_ui
    URI DanjiCam.Studio
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/DanjiCam/Studio"
    QML_FILES
        qml/Theme.qml
        qml/StudioToggle.qml
        qml/StudioSlider.qml
        qml/TopStatusBar.qml
        qml/SidebarNav.qml
        qml/PreviewCanvas.qml
        qml/TrackingDebugOverlay.qml
        qml/EffectLibraryPanel.qml
        qml/ActiveLayersPanel.qml
        qml/PresetsView.qml
        qml/GesturesView.qml
        qml/AssetsView.qml
        qml/SettingsView.qml
        qml/StudioWindow.qml)

target_include_directories(danji_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(danji_ui
    PUBLIC
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        danji::app
        danji::gesture
        danji::vfx
        danji::core
    PRIVATE
        Qt6::GuiPrivate
        nlohmann_json::nlohmann_json
        danji_warnings)

add_library(danji::ui ALIAS danji_ui)
