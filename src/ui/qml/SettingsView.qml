import QtQuick

Rectangle {
    id: root
    required property var viewModel

    radius: Theme.radiusLg
    color: Theme.bgPanel
    border.color: Theme.border

    readonly property var hotkeyPresets: [
        { label: "Ctrl+Alt+0", modifiers: 3, vk: 48 },
        { label: "Ctrl+Alt+9", modifiers: 3, vk: 57 },
        { label: "Ctrl+Shift+0", modifiers: 6, vk: 48 }
    ]

    Flickable {
        anchors.fill: parent
        anchors.margins: 16
        contentHeight: settingsCol.implicitHeight + 24
        clip: true

        Column {
            id: settingsCol
            width: parent.width
            spacing: 18

            Text {
                text: qsTr("Camera & Emergency Output Settings")
                color: Theme.textPrimary
                font.pixelSize: 15
                font.bold: true
            }

            // Camera selection & capture mode
            Rectangle {
                width: parent.width
                height: camCol.implicitHeight + 24
                radius: Theme.radiusMd
                color: Theme.bgCard
                border.color: Theme.border

                Column {
                    id: camCol
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 10

                    Item {
                        width: parent.width
                        height: 24
                        Text {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Camera Source & Capture Mode (FR-06, FR-07)")
                            color: Theme.textPrimary
                            font.pixelSize: 13
                            font.bold: true
                        }
                        Rectangle {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            height: 24
                            width: refLbl.implicitWidth + 16
                            radius: 4
                            color: Theme.bgPanel
                            border.color: Theme.borderStrong
                            Text {
                                id: refLbl
                                anchors.centerIn: parent
                                text: qsTr("Refresh Devices")
                                color: Theme.textSecondary
                                font.pixelSize: 10
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.viewModel.refreshCameras()
                            }
                        }
                    }

                    Flow {
                        width: parent.width
                        spacing: 8
                        Repeater {
                            model: root.viewModel.availableCameras
                            delegate: Rectangle {
                                required property var modelData
                                height: 30
                                width: camLbl.implicitWidth + 20
                                radius: Theme.radiusSm
                                color: Theme.cyanSoft
                                border.color: Theme.cyan
                                Text {
                                    id: camLbl
                                    anchors.centerIn: parent
                                    text: modelData.friendlyName
                                    color: Theme.textPrimary
                                    font.pixelSize: 11
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.selectCamera(modelData.symbolicLink)
                                }
                            }
                        }
                    }

                    Flow {
                        width: parent.width
                        spacing: 8
                        Repeater {
                            model: root.viewModel.availableCameraModes
                            delegate: Rectangle {
                                required property var modelData
                                height: 28
                                width: modeLbl.implicitWidth + 18
                                radius: Theme.radiusSm
                                color: modelData.selected ? Theme.accentSoft : Theme.bgPanel
                                border.color: modelData.selected ? Theme.accent : Theme.border
                                Text {
                                    id: modeLbl
                                    anchors.centerIn: parent
                                    text: modelData.label
                                    color: modelData.selected ? Theme.accent : Theme.textSecondary
                                    font.pixelSize: 11
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.selectCameraMode(modelData.index)
                                }
                            }
                        }
                    }
                }
            }

            // Camera hardware controls (Exposure / White Balance lock for Disappearance plate)
            Rectangle {
                width: parent.width
                height: ctrlCol.implicitHeight + 24
                radius: Theme.radiusMd
                color: Theme.bgCard
                border.color: Theme.border

                Column {
                    id: ctrlCol
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 10

                    Item {
                        width: parent.width
                        height: 26
                        Text {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Hardware Camera Controls (Prefer Frame Rate & Plate Exposure Lock)")
                            color: Theme.textPrimary
                            font.pixelSize: 13
                            font.bold: true
                        }
                        Row {
                            visible: root.viewModel.preferFrameRateSupported
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 8
                            Text {
                                text: qsTr("Prefer 60 FPS")
                                color: root.viewModel.preferFrameRate ? Theme.cyan : Theme.textSecondary
                                font.pixelSize: 11
                                font.bold: root.viewModel.preferFrameRate
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            StudioToggle {
                                checked: root.viewModel.preferFrameRate
                                activeColor: Theme.cyan
                                anchors.verticalCenter: parent.verticalCenter
                                onToggled: root.viewModel.setPreferFrameRate(!root.viewModel.preferFrameRate)
                            }
                        }
                    }

                    Repeater {
                        model: root.viewModel.cameraControls
                        delegate: Column {
                            required property var modelData
                            width: ctrlCol.width
                            spacing: 4

                            Item {
                                width: parent.width
                                height: 20
                                Text {
                                    anchors.left: parent.left
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.label
                                    color: Theme.textSecondary
                                    font.pixelSize: 11
                                }
                                StudioToggle {
                                    visible: modelData.isToggle
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    checked: modelData.value !== 0
                                    onToggled: root.viewModel.setCameraControl(
                                        modelData.key, modelData.value !== 0 ? 0 : 1)
                                }
                                Text {
                                    visible: !modelData.isToggle
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.value.toString()
                                    color: Theme.textPrimary
                                    font.pixelSize: 11
                                }
                            }

                            StudioSlider {
                                visible: !modelData.isToggle
                                width: parent.width
                                minValue: modelData.min
                                maxValue: modelData.max
                                step: modelData.step
                                value: modelData.value
                                onMoved: function(v) {
                                    root.viewModel.setCameraControl(modelData.key, Math.round(v))
                                }
                            }
                        }
                    }
                }
            }

            // Virtual Camera Output status (FR-14 / M4)
            Rectangle {
                width: parent.width
                height: vcamCol.implicitHeight + 24
                radius: Theme.radiusMd
                color: Theme.bgCard
                border.color: root.viewModel.virtualCameraStateLevel === "error" ? Theme.danger
                              : (root.viewModel.virtualCameraStateLevel === "warn" ? Theme.warning
                              : (root.viewModel.virtualCameraStateLevel === "ok" ? Theme.cyan : Theme.border))

                Column {
                    id: vcamCol
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8

                    Text {
                        text: qsTr("Virtual Camera Output (FR-14 / M4)")
                        color: Theme.textPrimary
                        font.pixelSize: 13
                        font.bold: true
                    }

                    Text {
                        text: qsTr("Status: %1").arg(root.viewModel.virtualCameraStatusText)
                        color: root.viewModel.virtualCameraStateLevel === "ok" ? Theme.cyan : Theme.textSecondary
                        font.pixelSize: 11
                        font.bold: root.viewModel.virtualCameraStateLevel === "ok"
                    }

                    Text {
                        visible: root.viewModel.virtualCameraHint.length > 0
                        text: root.viewModel.virtualCameraHint
                        color: root.viewModel.virtualCameraStateLevel === "error" ? Theme.danger
                               : (root.viewModel.virtualCameraStateLevel === "warn" ? Theme.warning : Theme.textMuted)
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        width: parent.width
                    }
                }
            }

            // AI Tracking Engine status (FR-09, M2.4)
            Rectangle {
                width: parent.width
                height: trkCol.implicitHeight + 24
                radius: Theme.radiusMd
                color: Theme.bgCard
                border.color: root.viewModel.trackingStateLevel === "error" ? Theme.danger
                              : (root.viewModel.trackingStateLevel === "warn" ? Theme.warning : Theme.border)

                Column {
                    id: trkCol
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 8

                    Text {
                        text: qsTr("AI Tracking Engine (FR-09 / M2.4)")
                        color: Theme.textPrimary
                        font.pixelSize: 13
                        font.bold: true
                    }

                    Text {
                        text: root.viewModel.trackingStateText === "Running"
                              ? qsTr("State: %1%2 · Provider: %3 · %4 Hz · Latency: %5 ms (p95: %6 ms) · Inference: %7 ms")
                                .arg(root.viewModel.trackingStateText)
                                .arg(root.viewModel.trackingDegraded ? " (Degraded)" : "")
                                .arg(root.viewModel.trackingProvider.length > 0 ? root.viewModel.trackingProvider : "GPU")
                                .arg(root.viewModel.trackingRateHz.toFixed(1))
                                .arg(root.viewModel.trackingLatencyMs.toFixed(1))
                                .arg(root.viewModel.trackingLatencyP95Ms.toFixed(1))
                                .arg(root.viewModel.trackingInferenceMs.toFixed(1))
                              : qsTr("State: %1%2")
                                .arg(root.viewModel.trackingStateText)
                                .arg(root.viewModel.trackingProvider.length > 0
                                     ? (" · Provider: " + root.viewModel.trackingProvider) : "")
                        color: Theme.textSecondary
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        width: parent.width
                    }

                    Text {
                        visible: root.viewModel.trackingLastError.length > 0
                        text: root.viewModel.trackingLastError
                        color: Theme.danger
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        width: parent.width
                    }
                }
            }

            // Emergency Clean-Camera Hotkey (EM-03, ADR-0011)
            Rectangle {
                width: parent.width
                height: hkCol.implicitHeight + 24
                radius: Theme.radiusMd
                color: Theme.bgCard
                border.color: root.viewModel.emergencyHotkeyConflict ? Theme.danger : Theme.border

                Column {
                    id: hkCol
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 10

                    Text {
                        text: qsTr("Emergency Clean-Camera Global Hotkey (FR-20 / EM-03)")
                        color: Theme.textPrimary
                        font.pixelSize: 13
                        font.bold: true
                    }

                    Text {
                        text: !root.viewModel.emergencyHotkeySupported
                              ? qsTr("Global hotkey registration arrives in M4 (in-app Ctrl+Alt+0 works while focused).")
                              : (root.viewModel.emergencyHotkeyConflict
                                 ? qsTr("Hotkey registration conflict! Select an alternate binding below.")
                                 : qsTr("Active binding: %1 (bypasses VFX compositor immediately without stopping capture)").arg(root.viewModel.emergencyHotkeyDisplay))
                        color: root.viewModel.emergencyHotkeyConflict ? Theme.danger : Theme.textSecondary
                        font.pixelSize: 11
                    }

                    Flow {
                        width: parent.width
                        spacing: 8
                        Repeater {
                            model: root.hotkeyPresets
                            delegate: Rectangle {
                                required property var modelData
                                readonly property bool active: root.viewModel.emergencyHotkeyDisplay === modelData.label
                                height: 28
                                width: hkLbl.implicitWidth + 20
                                radius: Theme.radiusSm
                                color: active ? Theme.warningSoft : Theme.bgPanel
                                border.color: active ? Theme.warning : Theme.border
                                Text {
                                    id: hkLbl
                                    anchors.centerIn: parent
                                    text: modelData.label
                                    color: active ? Theme.warning : Theme.textSecondary
                                    font.pixelSize: 11
                                    font.bold: active
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.setEmergencyHotkeyPreset(
                                        modelData.label, modelData.modifiers, modelData.vk)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
