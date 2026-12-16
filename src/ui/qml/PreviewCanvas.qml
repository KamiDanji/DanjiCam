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

            // Presence state pill (independent of Clean/Processed; needs plate to disappear per M3.4)
            Rectangle {
                readonly property bool canTogglePresence: root.viewModel.hasBackgroundPlate || root.viewModel.disappeared
                height: 22
                width: presText.implicitWidth + 16
                radius: 4
                color: root.viewModel.disappeared ? Theme.accentSoft : Theme.bgCard
                border.color: root.viewModel.disappeared ? Theme.accent : Theme.border
                opacity: canTogglePresence ? 1.0 : 0.65
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    id: presText
                    anchors.centerIn: parent
                    text: parent.canTogglePresence
                          ? qsTr("Presence: %1").arg(root.viewModel.presenceStateText)
                          : qsTr("Disappear (Needs Plate)")
                    color: root.viewModel.disappeared ? Theme.accent : Theme.textSecondary
                    font.pixelSize: 10
                    font.bold: root.viewModel.disappeared
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: parent.canTogglePresence ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: {
                        if (parent.canTogglePresence) {
                            root.viewModel.toggleDisappear()
                        } else if (root.viewModel.plateCountdownSeconds === 0) {
                            root.viewModel.startBackgroundPlateCountdown(3)
                        }
                    }
                }
            }

            // Background plate pill for Disappearance (FR-12, M3.4 3s countdown)
            Rectangle {
                height: 22
                width: plateText.implicitWidth + 16
                radius: 4
                color: root.viewModel.plateCountdownSeconds > 0 ? Theme.warningSoft
                       : (root.viewModel.hasBackgroundPlate ? Theme.successSoft : Theme.bgCard)
                border.color: root.viewModel.plateCountdownSeconds > 0 ? Theme.warning
                              : (root.viewModel.hasBackgroundPlate ? Theme.success : Theme.border)
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    id: plateText
                    anchors.centerIn: parent
                    text: root.viewModel.plateCountdownSeconds > 0
                          ? qsTr("Cancel (%1s)").arg(root.viewModel.plateCountdownSeconds)
                          : (root.viewModel.hasBackgroundPlate ? qsTr("Plate: Ready") : qsTr("Capture Plate (3s)"))
                    color: root.viewModel.plateCountdownSeconds > 0 ? Theme.warning
                           : (root.viewModel.hasBackgroundPlate ? Theme.success : Theme.textSecondary)
                    font.pixelSize: 10
                    font.bold: root.viewModel.plateCountdownSeconds > 0
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (root.viewModel.plateCountdownSeconds > 0) {
                            root.viewModel.cancelBackgroundPlateCountdown()
                        } else if (root.viewModel.hasBackgroundPlate) {
                            root.viewModel.clearBackgroundPlate()
                        } else {
                            root.viewModel.startBackgroundPlateCountdown(3)
                        }
                    }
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
                width: theaterLbl.implicitWidth + 18
                radius: Theme.radiusSm
                color: root.viewModel.theaterMode ? Theme.accentSoft : Theme.bgCard
                border.color: root.viewModel.theaterMode ? Theme.accent : Theme.border

                Text {
                    id: theaterLbl
                    anchors.centerIn: parent
                    text: root.viewModel.theaterMode ? qsTr("Exit Theater") : qsTr("Theater")
                    color: root.viewModel.theaterMode ? Theme.accent : Theme.textSecondary
                    font.pixelSize: 10
                    font.bold: true
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.viewModel.theaterMode = !root.viewModel.theaterMode
                }
            }

            Rectangle {
                height: 28
                width: trackHudLbl.implicitWidth + 18
                radius: Theme.radiusSm
                color: root.viewModel.showTrackingOverlay ? Theme.cyanSoft : Theme.bgCard
                border.color: root.viewModel.showTrackingOverlay ? Theme.cyan : Theme.border

                Text {
                    id: trackHudLbl
                    anchors.centerIn: parent
                    text: root.viewModel.showTrackingOverlay ? qsTr("Tracking HUD: ON") : qsTr("Tracking HUD")
                    color: root.viewModel.showTrackingOverlay ? Theme.cyan : Theme.textSecondary
                    font.pixelSize: 10
                    font.bold: true
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.viewModel.showTrackingOverlay = !root.viewModel.showTrackingOverlay
                }
            }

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

                // Loaded only when live shared D3D11 preview is inactive (zero CPU/RAM when live).
                Loader {
                    anchors.fill: parent
                    active: !liveSharedPreview.active
                    sourceComponent: Component {
                        SyntheticPreview {
                            viewModel: root.viewModel
                        }
                    }
                }

                // Kept visible so Qt Quick creates its RHI renderer; fades in once live frames arrive.
                D3D11SharedPreview {
                    id: liveSharedPreview
                    anchors.fill: parent
                    viewModel: root.viewModel
                    opacity: active ? 1.0 : 0.0
                }

                // Tracking debug overlay (M2.6 prep): instantiated lazily only when toggled ON.
                Loader {
                    anchors.fill: parent
                    active: root.viewModel.showTrackingOverlay
                    sourceComponent: Component {
                        TrackingDebugOverlay {
                            viewModel: root.viewModel
                        }
                    }
                }

                // 3-second Background Plate countdown overlay (M3.4, FR-12)
                Rectangle {
                    visible: root.viewModel.plateCountdownSeconds > 0
                    anchors.centerIn: parent
                    width: 280
                    height: root.viewModel.cleanOutput ? 132 : 112
                    radius: Theme.radiusLg
                    color: "#d90e1118"
                    border.color: Theme.warning
                    border.width: 2

                    Column {
                        anchors.centerIn: parent
                        spacing: 4
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: qsTr("Step out of frame...")
                            color: Theme.warning
                            font.pixelSize: 12
                            font.bold: true
                        }
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: root.viewModel.plateCountdownSeconds.toString()
                            color: "#ffffff"
                            font.pixelSize: 42
                            font.bold: true
                        }
                        Text {
                            visible: root.viewModel.cleanOutput
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: qsTr("Clean active: capture completes once Processed resumes")
                            color: Theme.textSecondary
                            font.pixelSize: 9
                        }
                    }
                }

                // User Emergency Clean-Camera banner (distinct from OutputFault per §7.4)
                Rectangle {
                    visible: root.viewModel.cleanOutput && root.viewModel.outputFaultState === "None"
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

                // Automatic OutputFault fallback banner (ARCHITECTURE §7.4)
                Rectangle {
                    visible: root.viewModel.outputFaultState !== "None"
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: 12
                    height: 28
                    width: faultRow.implicitWidth + 18
                    radius: 4
                    color: "#e6ef4444"

                    Row {
                        id: faultRow
                        anchors.centerIn: parent
                        spacing: 8
                        Text {
                            text: root.viewModel.outputFaultState === "Latched"
                                  ? qsTr("PROCESSED LATCHED TO CLEAN")
                                  : qsTr("PROCESSED DEGRADED")
                            color: "#ffffff"
                            font.pixelSize: 10
                            font.bold: true
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Rectangle {
                            visible: root.viewModel.outputFaultState === "Latched"
                            height: 20
                            width: resumeTxt.implicitWidth + 12
                            radius: 3
                            color: "#ffffff"
                            anchors.verticalCenter: parent.verticalCenter
                            Text {
                                id: resumeTxt
                                anchors.centerIn: parent
                                text: qsTr("Resume")
                                color: "#111318"
                                font.pixelSize: 10
                                font.bold: true
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.viewModel.resumeProcessedOutput()
                            }
                        }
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
