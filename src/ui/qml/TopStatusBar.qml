import QtQuick

Rectangle {
    id: root
    required property var viewModel

    height: 54
    color: Theme.bgPanel

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.border
    }

    Row {
        anchors.left: parent.left
        anchors.leftMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 12

        // Brand emblem
        Rectangle {
            width: 30
            height: 30
            radius: 8
            color: Theme.accent
            anchors.verticalCenter: parent.verticalCenter

            Text {
                anchors.centerIn: parent
                text: "DC"
                color: "#ffffff"
                font.pixelSize: 12
                font.bold: true
            }
        }

        Column {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 1
            Text {
                text: qsTr("Danji Cam Studio")
                color: Theme.textPrimary
                font.pixelSize: 14
                font.bold: true
            }
            Text {
                text: qsTr("v%1 · %2").arg(root.viewModel.versionText).arg(root.viewModel.rhiName)
                color: Theme.textMuted
                font.pixelSize: 10
            }
        }

        // Divider
        Rectangle {
            width: 1
            height: 26
            color: Theme.border
            anchors.verticalCenter: parent.verticalCenter
        }

        // Camera connection status pill (M1: Running / Starting / Lost / Busy / Error / Stopped)
        Rectangle {
            height: 30
            width: camRow.implicitWidth + 20
            radius: Theme.radiusSm
            color: root.viewModel.cameraStatusLevel === "error" ? Theme.dangerSoft
                   : (root.viewModel.cameraStatusLevel === "warn" ? Theme.warningSoft : Theme.bgCard)
            border.color: root.viewModel.cameraStatusLevel === "error" ? Theme.danger
                          : (root.viewModel.cameraStatusLevel === "warn" ? Theme.warning : Theme.border)
            anchors.verticalCenter: parent.verticalCenter

            Row {
                id: camRow
                anchors.centerIn: parent
                spacing: 7
                Rectangle {
                    width: 8
                    height: 8
                    radius: 4
                    color: root.viewModel.cameraStatusLevel === "ok" ? Theme.success
                           : (root.viewModel.cameraStatusLevel === "warn" ? Theme.warning
                           : (root.viewModel.cameraStatusLevel === "error" ? Theme.danger : Theme.textMuted))
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: root.viewModel.cameraStatusLevel === "ok"
                          ? (root.viewModel.cameraName + " (" + root.viewModel.cameraModeText + ")")
                          : (root.viewModel.cameraName + " · " + root.viewModel.cameraStatusText)
                    color: Theme.textPrimary
                    font.pixelSize: 11
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }

        // Virtual camera status pill (M4: Off / NotInstalled / Idle / Streaming / Busy / Error)
        Rectangle {
            height: 30
            width: vcamRow.implicitWidth + 20
            radius: Theme.radiusSm
            color: root.viewModel.virtualCameraStateLevel === "ok" ? Theme.cyanSoft
                   : (root.viewModel.virtualCameraStateLevel === "error" ? Theme.dangerSoft
                   : (root.viewModel.virtualCameraStateLevel === "warn" ? Theme.warningSoft : Theme.bgCard))
            border.color: root.viewModel.virtualCameraStateLevel === "ok" ? Theme.cyan
                          : (root.viewModel.virtualCameraStateLevel === "error" ? Theme.danger
                          : (root.viewModel.virtualCameraStateLevel === "warn" ? Theme.warning : Theme.border))
            anchors.verticalCenter: parent.verticalCenter

            Row {
                id: vcamRow
                anchors.centerIn: parent
                spacing: 7
                Rectangle {
                    width: 8
                    height: 8
                    radius: 4
                    color: root.viewModel.virtualCameraStateLevel === "ok" ? Theme.cyan
                           : (root.viewModel.virtualCameraStateLevel === "error" ? Theme.danger
                           : (root.viewModel.virtualCameraStateLevel === "warn" ? Theme.warning : Theme.textMuted))
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: qsTr("Virtual Cam: %1").arg(root.viewModel.virtualCameraStatusText)
                    color: Theme.textPrimary
                    font.pixelSize: 11
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }

        // AI Tracking engine status pill (M2.4: Off / Loading / Running / Unavailable)
        Rectangle {
            visible: root.viewModel.trackingStateText !== "Off"
            height: 30
            width: trkRow.implicitWidth + 20
            radius: Theme.radiusSm
            color: root.viewModel.trackingStateLevel === "error" ? Theme.dangerSoft
                   : (root.viewModel.trackingStateLevel === "warn" ? Theme.warningSoft : Theme.bgCard)
            border.color: root.viewModel.trackingStateLevel === "error" ? Theme.danger
                          : (root.viewModel.trackingStateLevel === "warn" ? Theme.warning : Theme.border)
            anchors.verticalCenter: parent.verticalCenter

            Row {
                id: trkRow
                anchors.centerIn: parent
                spacing: 7
                Rectangle {
                    width: 8
                    height: 8
                    radius: 4
                    color: root.viewModel.trackingStateLevel === "ok" ? Theme.success
                           : (root.viewModel.trackingStateLevel === "warn" ? Theme.warning
                           : (root.viewModel.trackingStateLevel === "error" ? Theme.danger : Theme.textMuted))
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: root.viewModel.trackingStateText === "Running"
                          ? qsTr("Track: %1 · %2 Hz")
                            .arg(root.viewModel.trackingProvider.length > 0 ? root.viewModel.trackingProvider : "GPU")
                            .arg(root.viewModel.trackingRateHz.toFixed(0))
                          : qsTr("Track: %1").arg(root.viewModel.trackingStateText)
                    color: Theme.textPrimary
                    font.pixelSize: 11
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }
    }

    // Right side: Telemetry + Emergency Clean-Camera Output Switch
    Row {
        anchors.right: parent.right
        anchors.rightMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 12

        // FPS & GPU telemetry pill
        Rectangle {
            height: 30
            width: perfRow.implicitWidth + 20
            radius: Theme.radiusSm
            color: Theme.bgInput
            border.color: Theme.border
            anchors.verticalCenter: parent.verticalCenter

            Row {
                id: perfRow
                anchors.centerIn: parent
                spacing: 10
                Text {
                    text: "Cam " + root.viewModel.captureFps.toFixed(0) + " fps"
                    color: Theme.cyan
                    font.pixelSize: 11
                }
                Text {
                    text: "Out " + root.viewModel.outputFps.toFixed(1) + " FPS"
                    color: Theme.success
                    font.pixelSize: 11
                    font.bold: true
                }
                Text {
                    text: root.viewModel.gpuFrameMs.toFixed(2) + " ms"
                    color: Theme.textSecondary
                    font.pixelSize: 11
                }
                Text {
                    visible: root.viewModel.droppedFrames > 0
                    text: "Drop " + root.viewModel.droppedFrames
                    color: Theme.warning
                    font.pixelSize: 11
                    font.bold: true
                }
                Text {
                    text: qsTr("Tier: %1").arg(root.viewModel.governorLevel)
                    color: Theme.textMuted
                    font.pixelSize: 11
                }
            }
        }

        // Emergency Clean-Camera Output Switch (ARCHITECTURE §7.2 / EM-03)
        Rectangle {
            height: 32
            width: cleanRow.implicitWidth + 22
            radius: Theme.radiusSm
            color: root.viewModel.cleanOutput ? Theme.warning : Theme.bgCard
            border.color: root.viewModel.cleanOutput ? Theme.warning : Theme.borderStrong
            anchors.verticalCenter: parent.verticalCenter

            Row {
                id: cleanRow
                anchors.centerIn: parent
                spacing: 8
                Rectangle {
                    width: 8
                    height: 8
                    radius: 4
                    color: root.viewModel.cleanOutput ? "#111318" : Theme.accent
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: root.viewModel.cleanOutput
                          ? qsTr("CLEAN CAMERA (BYPASS)")
                          : qsTr("OUTPUT: PROCESSED")
                    color: root.viewModel.cleanOutput ? "#111318" : Theme.textPrimary
                    font.pixelSize: 11
                    font.bold: true
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    visible: root.viewModel.emergencyHotkeySupported
                    text: root.viewModel.emergencyHotkeyConflict
                          ? qsTr("Hotkey Conflict!")
                          : root.viewModel.emergencyHotkeyDisplay
                    color: root.viewModel.emergencyHotkeyConflict
                           ? Theme.danger
                           : (root.viewModel.cleanOutput ? "#2b2100" : Theme.textMuted)
                    font.pixelSize: 10
                    font.bold: root.viewModel.emergencyHotkeyConflict
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.viewModel.toggleCleanOutput()
            }
        }
    }
}
