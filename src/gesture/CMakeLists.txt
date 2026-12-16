# Gestures (M2.5): rule-based recognition on TrackingResult and user mappings. CPU only.
danji_add_subsystem(gesture
    SOURCES
        hand_pose.cpp
        recognizer.cpp
    DEPS
        tracking)
