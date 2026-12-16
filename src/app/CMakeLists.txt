# Engine composition (M1.3): the real EngineController. No Qt (ADR-0008).
danji_add_subsystem(app
    SOURCES
        pipeline.cpp
        pipeline_logic.cpp
    DEPS
        capture
        tracking
        gesture
        vfx
        compositor
        output
        vcam
    LINK
        ole32)
