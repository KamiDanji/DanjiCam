danji_add_subsystem(core
    SOURCES
        error.cpp
        log.cpp
    LINK
        danji_platform
        spdlog::spdlog)

target_include_directories(danji_core PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>)
