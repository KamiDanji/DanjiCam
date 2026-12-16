# Engine subsystems. The DEPS lists ARE the dependency rule (ARCHITECTURE §3);
# tools/check_dependencies.ps1 enforces the same graph on #include lines.
# No engine target links Qt (ADR-0008).

add_subdirectory(core)
add_subdirectory(gpu)
add_subdirectory(vcam)                          # M4: virtual camera transport and source; never -> gpu/app/ui

# Contract-only subsystems until their milestones land.
add_subdirectory(output)                        # M1: output thread, Clean path, preview; never -> compositor (§7.2)
add_subdirectory(capture)                       # M1: Media Foundation (ADR-0004)
add_subdirectory(tracking)                      # M2: Windows ML inference
add_subdirectory(gesture)                       # M2: rule-based gestures and mappings
add_subdirectory(vfx)                           # Antigravity: GPU VFX & particle system
add_subdirectory(compositor)                    # M3: layers and disappearance on the compose thread
add_subdirectory(app)                           # M1: real EngineController (pipeline)

if(DANJI_BUILD_APP)
    add_subdirectory(ui)                        # Antigravity: Qt 6 Quick Studio UI (ADR-0008)
endif()
