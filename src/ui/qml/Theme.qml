pragma Singleton
import QtQuick

QtObject {
    // Deep studio surfaces
    readonly property color bgBase:       "#0d0f14"
    readonly property color bgPanel:      "#13161f"
    readonly property color bgCard:       "#191d28"
    readonly property color bgCardHover:  "#202636"
    readonly property color bgInput:      "#0f121a"
    readonly property color border:       "#252b3b"
    readonly property color borderStrong: "#343d54"

    // Typography
    readonly property color textPrimary:   "#eef2ff"
    readonly property color textSecondary: "#9aa4bc"
    readonly property color textMuted:     "#636d85"

    // Accents (anime-inspired rose + studio cyan + semantic states)
    readonly property color accent:        "#ff4b8b"
    readonly property color accentSoft:    "#38ff4b8b"
    readonly property color cyan:          "#38bdf8"
    readonly property color cyanSoft:      "#2638bdf8"
    readonly property color success:       "#22c55e"
    readonly property color successSoft:   "#2422c55e"
    readonly property color warning:       "#f59e0b"
    readonly property color warningSoft:   "#2af59e0b"
    readonly property color danger:        "#ef4444"
    readonly property color dangerSoft:    "#2aef4444"

    readonly property int radiusSm: 6
    readonly property int radiusMd: 10
    readonly property int radiusLg: 14
}
