import QtQuick

Rectangle {
    id: root
    required property var viewModel

    width: 76
    color: Theme.bgPanel

    Rectangle {
        anchors.right: parent.right
        width: 1
        height: parent.height
        color: Theme.border
    }

    readonly property var navItems: [
        { id: "studio",   badge: "ST", label: "Studio" },
        { id: "effects",  badge: "FX", label: "Effects" },
        { id: "layers",   badge: "LY", label: "Layers" },
        { id: "gestures", badge: "GS", label: "Gestures" },
        { id: "presets",  badge: "PR", label: "Presets" },
        { id: "assets",   badge: "AS", label: "Assets" },
        { id: "settings", badge: "CF", label: "Config" }
    ]

    Column {
        anchors.top: parent.top
        anchors.topMargin: 12
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 6

        Repeater {
            model: root.navItems
            delegate: Rectangle {
                required property var modelData
                readonly property bool isActive: root.viewModel.activeNav === modelData.id

                width: 60
                height: 54
                radius: Theme.radiusMd
                color: isActive ? Theme.accentSoft : (navArea.containsMouse ? Theme.bgCard : "transparent")
                border.color: isActive ? Theme.accent : "transparent"

                Column {
                    anchors.centerIn: parent
                    spacing: 4
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: modelData.badge
                        color: isActive ? Theme.accent : Theme.textSecondary
                        font.pixelSize: 13
                        font.bold: true
                    }
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: modelData.label
                        color: isActive ? Theme.textPrimary : Theme.textMuted
                        font.pixelSize: 10
                    }
                }

                MouseArea {
                    id: navArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.viewModel.activeNav = modelData.id
                }
            }
        }
    }

    // Bottom GPU adapter indicator
    Column {
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 12
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 2

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "GPU"
            color: Theme.textMuted
            font.pixelSize: 9
            font.bold: true
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "D3D11"
            color: Theme.cyan
            font.pixelSize: 10
            font.bold: true
        }
    }
}
