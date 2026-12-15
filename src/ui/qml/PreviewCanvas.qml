import QtQuick
import DanjiCam.Studio

Item {
    id: root
    required property var viewModel

    // Main stage card
    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusLg
        color: Theme.bgPanel
        border.color: root.viewModel.cleanOutput ? Theme.warning : Theme.border
        border.width: root.viewModel.cleanOutput ? 2 : 1

        // Stage header
        Row {
            id: headerRow
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 14
            height: 28
            spacing: 10

            Text {
                text: qsTr("Live Virtual Camera Preview")
                color: Theme.textPrimary
                font.pixelSize: 13
                font.bold: true
                anchors.verticalCenter: parent.verticalCenter
            }

            // Effective Output Source badge (always visible per EM acceptance criterion 5)
            Rectangle {
                height: 22
                width: srcText.implicitWidth + 16
                radius: 4
                color: root.viewModel.cleanOutput ? Theme.warningSoft : Theme.accentSoft
                border.color: root.viewModel.cleanOutput ? Theme.warning : Theme.accent
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    id: srcText
                    anchors.centerIn: parent
                    text: root.viewModel.effectiveSourceText
                    color: root.viewModel.cleanOutput ? Theme.warning : Theme.accent
                    font.pixelSize: 10
                    font.bold: true
                }
            }

            // Presence state pill (independent of Clean/Processed)
            Rectangle {
                height: 22
                width: presText.implicitWidth + 16
                radius: 4
                color: Theme.bgCard
                border.color: Theme.border
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    id: presText
                    anchors.centerIn: parent
                    text: qsTr("Presence: %1").arg(root.viewModel.presenceStateText)
                    color: Theme.textSecondary
                    font.pixelSize: 10
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.viewModel.toggleDisappear()
                }
            }
        }

        // Quick action buttons on top-right of stage
        Row {
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 12
            spacing: 8

            Rectangle {
                height: 28
                width: burstLabel.implicitWidth + 20
                radius: Theme.radiusSm
                color: burstArea.containsMouse ? "#ff649b" : Theme.accent

                Text {
                    id: burstLabel
                    anchors.centerIn: parent
                    text: qsTr("Trigger Heart Burst")
                    color: "#ffffff"
                    font.pixelSize: 11
                    font.bold: true
                }

                MouseArea {
                    id: burstArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.viewModel.triggerAllBursts()
                }
            }
        }

        // 16:9 Live Synthetic Preview Canvas
        Item {
            id: viewportHost
            anchors.top: headerRow.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: footerRow.top
            anchors.margins: 14

            Rectangle {
                id: frameContainer
                readonly property real targetAspect: 16.0 / 9.0
                width: (viewportHost.width / Math.max(1, viewportHost.height) > targetAspect)
                       ? viewportHost.height * targetAspect
                       : viewportHost.width
                height: width / targetAspect
                anchors.centerIn: parent
                radius: Theme.radiusMd
                color: "#090b10"
                clip: true
                border.color: Theme.borderStrong

                SyntheticPreview {
                    anchors.fill: parent
                    viewModel: root.viewModel
                }

                // Clean bypass banner overlay inside preview border
                Rectangle {
                    visible: root.viewModel.cleanOutput
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: 12
                    height: 26
                    width: cleanBanner.implicitWidth + 18
                    radius: 4
                    color: "#d9f59e0b"

                    Text {
                        id: cleanBanner
                        anchors.centerIn: parent
                        text: qsTr("EMERGENCY CLEAN CAMERA · VFX BYPASSED")
                        color: "#111318"
                        font.pixelSize: 10
                        font.bold: true
                    }
                }
            }
        }

        // Stage footer with hardware adapter & scope note
        Row {
            id: footerRow
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 12
            height: 22
            spacing: 16

            Text {
                text: qsTr("Adapter: %1").arg(root.viewModel.adapterName)
                color: Theme.textMuted
                font.pixelSize: 11
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                text: qsTr("Output Scope: Virtual Camera Only (No Desktop / Game Overlays)")
                color: Theme.textMuted
                font.pixelSize: 11
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}
