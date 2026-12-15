import QtQuick

Rectangle {
    id: root
    required property var viewModel

    radius: Theme.radiusLg
    color: Theme.bgPanel
    border.color: Theme.border

    Column {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 14

        // Header + Save current stack as preset bar
        Item {
            width: parent.width
            height: 32

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Effect Presets")
                color: Theme.textPrimary
                font.pixelSize: 15
                font.bold: true
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8

                Rectangle {
                    width: 220
                    height: 30
                    radius: Theme.radiusSm
                    color: Theme.bgInput
                    border.color: presetNameInput.activeFocus ? Theme.accent : Theme.border

                    TextInput {
                        id: presetNameInput
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        verticalAlignment: TextInput.AlignVCenter
                        color: Theme.textPrimary
                        font.pixelSize: 11
                        clip: true

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("New preset name...")
                            color: Theme.textMuted
                            font.pixelSize: 11
                            visible: presetNameInput.text.length === 0
                        }
                    }
                }

                Rectangle {
                    height: 30
                    width: saveLbl.implicitWidth + 22
                    radius: Theme.radiusSm
                    color: saveArea.containsMouse ? "#ff649b" : Theme.accent

                    Text {
                        id: saveLbl
                        anchors.centerIn: parent
                        text: qsTr("+ Save Current Stack")
                        color: "#ffffff"
                        font.pixelSize: 11
                        font.bold: true
                    }

                    MouseArea {
                        id: saveArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            if (presetNameInput.text.trim().length > 0) {
                                root.viewModel.saveCurrentAsPreset(presetNameInput.text)
                                presetNameInput.text = ""
                            }
                        }
                    }
                }
            }
        }

        // Preset cards grid
        GridView {
            width: parent.width
            height: parent.height - 46
            cellWidth: 260
            cellHeight: 136
            clip: true
            model: root.viewModel.presets

            delegate: Item {
                required property var modelData
                width: 248
                height: 124

                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radiusMd
                    color: pArea.containsMouse ? Theme.bgCardHover : Theme.bgCard
                    border.color: pArea.containsMouse ? Theme.borderStrong : Theme.border

                    MouseArea {
                        id: pArea
                        anchors.fill: parent
                        hoverEnabled: true
                    }

                    Column {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 6

                        Item {
                            width: parent.width
                            height: 20

                            Text {
                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.name
                                color: Theme.textPrimary
                                font.pixelSize: 13
                                font.bold: true
                            }

                            Rectangle {
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                height: 18
                                width: cntTxt.implicitWidth + 10
                                radius: 4
                                color: Theme.cyanSoft
                                Text {
                                    id: cntTxt
                                    anchors.centerIn: parent
                                    text: qsTr("%1 layers").arg(modelData.layerCount)
                                    color: Theme.cyan
                                    font.pixelSize: 9
                                    font.bold: true
                                }
                            }
                        }

                        Text {
                            width: parent.width
                            height: 36
                            text: modelData.description
                            color: Theme.textSecondary
                            font.pixelSize: 11
                            wrapMode: Text.WordWrap
                            elide: Text.ElideRight
                        }

                        Row {
                            width: parent.width
                            spacing: 8

                            Rectangle {
                                width: modelData.builtin ? parent.width : parent.width - 34
                                height: 28
                                radius: Theme.radiusSm
                                color: applyArea.containsMouse ? Theme.accent : Theme.bgPanel
                                border.color: Theme.accent

                                Text {
                                    anchors.centerIn: parent
                                    text: qsTr("Apply Preset")
                                    color: applyArea.containsMouse ? "#ffffff" : Theme.accent
                                    font.pixelSize: 11
                                    font.bold: true
                                }

                                MouseArea {
                                    id: applyArea
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.applyPreset(modelData.id)
                                }
                            }

                            Rectangle {
                                visible: !modelData.builtin
                                width: 26
                                height: 28
                                radius: Theme.radiusSm
                                color: Theme.dangerSoft
                                border.color: Theme.danger

                                Text {
                                    anchors.centerIn: parent
                                    text: "x"
                                    color: Theme.danger
                                    font.pixelSize: 11
                                    font.bold: true
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.deletePreset(modelData.id)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
