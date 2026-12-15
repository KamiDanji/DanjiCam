# Shared build settings and the helper that defines every engine subsystem target.
#
# Dependency rule (ARCHITECTURE §3) is expressed here through DEPS and checked
# independently by tools/check_dependencies.ps1 (CTest label "lint").

# Platform definitions. PUBLIC through danji_core, so every consumer of the
# public headers sees the same Windows API surface.
add_library(danji_platform INTERFACE)
target_compile_definitions(danji_platform INTERFACE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
    _WIN32_WINNT=0x0A00   # Windows 10+ headers; Windows 11 features are checked at runtime (Q-02)
    WINVER=0x0A00)

# Warning and conformance flags for first-party code only (never propagated).
add_library(danji_warnings INTERFACE)
target_compile_options(danji_warnings INTERFACE
    /W4 /WX
    /permissive-
    /utf-8
    /Zc:__cplusplus
    /Zc:preprocessor
    /EHsc
    /external:W0)          # headers from vcpkg/Qt/SDK (SYSTEM includes) stay quiet

# danji_add_subsystem(<name> [SOURCES ...] [DEPS ...] [LINK ...])
#   Defines target danji_<name> with alias danji::<name>.
#   Without SOURCES it is an INTERFACE target (contract headers only).
#   DEPS: other danji subsystems (names, not targets). LINK: other libraries.
function(danji_add_subsystem name)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEPS;LINK" ${ARGN})
    set(target danji_${name})

    set(dep_targets "")
    foreach(dep IN LISTS ARG_DEPS)
        list(APPEND dep_targets danji::${dep})
    endforeach()

    if(ARG_SOURCES)
        add_library(${target} STATIC ${ARG_SOURCES})
        target_link_libraries(${target} PUBLIC ${dep_targets} ${ARG_LINK} PRIVATE danji_warnings)
    else()
        add_library(${target} INTERFACE)
        target_link_libraries(${target} INTERFACE ${dep_targets} ${ARG_LINK})
    endif()
    add_library(danji::${name} ALIAS ${target})
endfunction()

# Applies first-party settings to an executable (apps, tests).
function(danji_configure_executable target)
    target_link_libraries(${target} PRIVATE danji_warnings)
endfunction()
