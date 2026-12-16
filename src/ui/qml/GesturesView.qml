import QtQuick

Rectangle {
    id: root
    required property var viewModel

    radius: Theme.radiusLg
    color: Theme.bgPanel
    border.color: Theme.border

    property string draftGestureId: "builtin.peace"
    property string draftPhase: "Begin"
    property string draftActionType: "TriggerEffect"

    readonly property var selectedGestureInfo: {
        var list = root.viewModel.availableGestures || []
        for (var i = 0; i < list.length; ++i) {
            if (list[i].id === root.draftGestureId) return list[i]
        }
        return list.length > 0 ? list[0] : ({ id: "", displayName: "", description: "", supportsHold: false })
    }

    readonly property var phases: ["Begin", "Hold", "End"]
    readonly property var actions: ["TriggerEffect", "ToggleLayer", "Disappear", "Reappear", "SwitchPreset"]

    Column {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        Item {
            width: parent.width
            height: 24

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Gesture Mappings (FR-10, FR-12)")
                color: Theme.textPrimary
                font.pixelSize: 15
                font.bold: true
            }

            // Live M2.6 recognized gesture monitor pill
            Rectangle {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                height: 22
                width: liveGestTxt.implicitWidth + 16
                radius: 4
                color: root.viewModel.lastGestureLabel.length > 0 ? Theme.accentSoft : Theme.bgCard
                border.color: root.viewModel.lastGestureLabel.length > 0 ? Theme.accent : Theme.border

                Text {
                    id: liveGestTxt
                    anchors.centerIn: parent
                    text: root.viewModel.lastGestureLabel.length > 0
                          ? qsTr("Live: %1").arg(root.viewModel.lastGestureLabel)
                          : qsTr("Live: Listening...")
                    color: root.viewModel.lastGestureLabel.length > 0 ? Theme.accent : Theme.textMuted
                    font.pixelSize: 10
                    font.bold: root.viewModel.lastGestureLabel.length > 0
                }
            }
        }

        // ADR-0010 safety invariant reminder
        Rectangle {
            width: parent.width
            height: 28
            radius: Theme.radiusSm
            color: Theme.warningSoft
            border.color: Theme.warning

            Text {
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                anchors.leftMargin: 10
                text: qsTr("Safety: Emergency Clean-Camera (Ctrl+Alt+0) is never mappable to gestures (ADR-0010).")
                color: Theme.warning
                font.pixelSize: 10
                font.bold: true
            }
        }

        // Builder bar to add a new mapping
        Rectangle {
            width: parent.width
            height: builderCol.implicitHeight + 20
            radius: Theme.radiusMd
            color: Theme.bgCard
            border.color: Theme.border

            Column {
                id: builderCol
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8

                Text {
                    text: qsTr("New Mapping")
                    color: Theme.textSecondary
                    font.pixelSize: 11
                    font.bold: true
                }

                // Gesture chips
                Flow {
                    width: parent.width
                    spacing: 6
                    Repeater {
                        model: root.viewModel.availableGestures
                        delegate: Rectangle {
                            required property var modelData
                            readonly property bool active: root.draftGestureId === modelData.id
                            height: 24
                            width: gTxt.implicitWidth + 14
                            radius: 4
                            color: active ? Theme.cyanSoft : Theme.bgPanel
                            border.color: active ? Theme.cyan : Theme.border
                            Text {
                                id: gTxt
                                anchors.centerIn: parent
                                text: modelData.displayName
                                color: active ? Theme.cyan : Theme.textSecondary
                                font.pixelSize: 10
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    root.draftGestureId = modelData.id
                                    if (!modelData.supportsHold && root.draftPhase === "Hold") {
                                        root.draftPhase = "Begin"
                                    }
                                }
                            }
                        }
                    }
                }

                Text {
                    visible: Boolean(root.selectedGestureInfo.description && root.selectedGestureInfo.description.length > 0)
                    width: parent.width
                    text: root.selectedGestureInfo.description || ""
                    color: Theme.textMuted
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                }

                // Phase + Action chips
                Flow {
                    width: parent.width
                    spacing: 6
                    Repeater {
                        model: root.phases
                        delegate: Rectangle {
                            required property string modelData
                            readonly property bool allowed: modelData !== "Hold" || Boolean(root.selectedGestureInfo.supportsHold)
                            readonly property bool active: root.draftPhase === modelData && allowed
                            height: 22
                            width: pTxt.implicitWidth + 12
                            radius: 4
                            opacity: allowed ? 1.0 : 0.38
                            color: active ? Theme.accentSoft : Theme.bgPanel
                            border.color: active ? Theme.accent : Theme.border
                            Text {
                                id: pTxt
                                anchors.centerIn: parent
                                text: modelData
                                color: active ? Theme.accent : Theme.textSecondary
                                font.pixelSize: 10
                            }
                            MouseArea {
                                anchors.fill: parent
                                enabled: parent.allowed
                                cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                onClicked: root.draftPhase = modelData
                            }
                        }
                    }
                    Repeater {
                        model: root.actions
                        delegate: Rectangle {
                            required property string modelData
                            readonly property bool active: root.draftActionType === modelData
                            height: 22
                            width: aTxt.implicitWidth + 12
                            radius: 4
                            color: active ? Theme.accentSoft : Theme.bgPanel
                            border.color: active ? Theme.accent : Theme.border
                            Text {
                                id: aTxt
                                anchors.centerIn: parent
                                text: modelData
                                color: active ? Theme.accent : Theme.textSecondary
                                font.pixelSize: 10
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.draftActionType = modelData
                            }
                        }
                    }
                }

                Rectangle {
                    width: addMapTxt.implicitWidth + 24
                    height: 28
                    radius: Theme.radiusSm
                    color: addMapArea.containsMouse ? "#ff649b" : Theme.accent

                    Text {
                        id: addMapTxt
                        anchors.centerIn: parent
                        text: qsTr("+ Add Gesture Mapping")
                        color: "#ffffff"
                        font.pixelSize: 11
                        font.bold: true
                    }

                    MouseArea {
                        id: addMapArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            var target = root.viewModel.selectedLayerId
                            if (root.draftActionType === "SwitchPreset") {
                                target = "builtin.romantic_hearts"
                            }
                            root.viewModel.addGestureMapping(
                                root.draftGestureId, root.draftPhase, root.draftActionType,
                                target, 0.75, 600)
                        }
                    }
                }
            }
        }

        // Active mappings list
        ListView {
            width: parent.width
            height: parent.height - builderCol.implicitHeight - 108
            spacing: 8
            clip: true
            model: root.viewModel.gestureMappings

            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                height: 84
                radius: Theme.radiusMd
                color: Theme.bgCard
                border.color: Theme.border

                Column {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 6

                    Item {
                        width: parent.width
                        height: 22

                        Row {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 8

                            Rectangle {
                                height: 20
                                width: gnTxt.implicitWidth + 12
                                radius: 4
                                color: Theme.cyanSoft
                                Text {
                                    id: gnTxt
                                    anchors.centerIn: parent
                                    text: modelData.gestureName + " · " + modelData.phase
                                    color: Theme.cyan
                                    font.pixelSize: 10
                                    font.bold: true
                                }
                            }

                            Text {
                                text: "-> " + modelData.actionSummary
                                color: Theme.textPrimary
                                font.pixelSize: 12
                                font.bold: true
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }

                        Rectangle {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            width: 22; height: 22; radius: 4
                            color: Theme.dangerSoft; border.color: Theme.danger
                            Text { anchors.centerIn: parent; text: "x"; color: Theme.danger; font.pixelSize: 10; font.bold: true }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.viewModel.removeGestureMapping(modelData.index)
                            }
                        }
                    }

                    Row {
                        width: parent.width
                        spacing: 16

                        Column {
                            width: (parent.width - 16) * 0.5
                            spacing: 2
                            Item {
                                width: parent.width; height: 14
                                Text { anchors.left: parent.left; text: qsTr("Min Confidence"); color: Theme.textMuted; font.pixelSize: 10 }
                                Text { anchors.right: parent.right; text: Math.round(modelData.minConfidence * 100) + "%"; color: Theme.textSecondary; font.pixelSize: 10 }
                            }
                            StudioSlider {
                                width: parent.width
                                minValue: 0.4; maxValue: 0.98; step: 0.02
                                value: modelData.minConfidence
                                onMoved: function(v) {
                                    root.viewModel.updateGestureMappingConfidence(modelData.index, v)
                                }
                            }
                        }

                        Column {
                            width: (parent.width - 16) * 0.5
                            spacing: 2
                            Item {
                                width: parent.width; height: 14
                                Text { anchors.left: parent.left; text: qsTr("Cooldown"); color: Theme.textMuted; font.pixelSize: 10 }
                                Text { anchors.right: parent.right; text: modelData.cooldownMs + " ms"; color: Theme.textSecondary; font.pixelSize: 10 }
                            }
                            StudioSlider {
                                width: parent.width
                                minValue: 100; maxValue: 3000; step: 50
                                value: modelData.cooldownMs
                                fillColor: Theme.cyan
                                onMoved: function(v) {
                                    root.viewModel.updateGestureMappingCooldown(modelData.index, Math.round(v))
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
