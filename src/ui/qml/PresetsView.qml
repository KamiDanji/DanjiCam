import QtQuick
import QtQuick.Dialogs

Rectangle {
    id: root
    required property var viewModel
    property string pendingExportPresetId: ""

    FileDialog {
        id: importPresetDialog
        title: qsTr("Import Preset JSON")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Danji Cam Preset (*.json)")]
        onAccepted: {
            if (root.viewModel.importPresetFromPath(selectedFile.toString())) {
                presetPathInput.text = ""
            }
        }
    }

    FileDialog {
        id: exportPresetDialog
        title: qsTr("Export Preset JSON")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "json"
        nameFilters: [qsTr("Danji Cam Preset (*.json)")]
        onAccepted: {
            if (root.pendingExportPresetId.length > 0) {
                root.viewModel.exportPresetToPath(root.pendingExportPresetId, selectedFile.toString())
                root.pendingExportPresetId = ""
            }
        }
    }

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

        // JSON Import / Export path bar + native Browse dialog
        Row {
            width: parent.width
            spacing: 8

            Rectangle {
                width: parent.width - browseJsonBtn.width - importBtn.width - 16
                height: 28
                radius: Theme.radiusSm
                color: Theme.bgInput
                border.color: presetPathInput.activeFocus ? Theme.cyan : Theme.border

                TextInput {
                    id: presetPathInput
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    verticalAlignment: TextInput.AlignVCenter
                    color: Theme.textPrimary
                    font.pixelSize: 11
                    clip: true

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Browse or enter .json path for import / export...")
                        color: Theme.textMuted
                        font.pixelSize: 11
                        visible: presetPathInput.text.length === 0
                    }
                }
            }

            Rectangle {
                id: browseJsonBtn
                height: 28
                width: browseJsonLbl.implicitWidth + 18
                radius: Theme.radiusSm
                color: browseJsonArea.containsMouse ? Theme.bgCardHover : Theme.bgCard
                border.color: Theme.borderStrong

                Text {
                    id: browseJsonLbl
                    anchors.centerIn: parent
                    text: qsTr("Browse...")
                    color: Theme.textPrimary
                    font.pixelSize: 11
                    font.bold: true
                }

                MouseArea {
                    id: browseJsonArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: importPresetDialog.open()
                }
            }

            Rectangle {
                id: importBtn
                height: 28
                width: importLbl.implicitWidth + 20
                radius: Theme.radiusSm
                color: importArea.containsMouse ? Theme.bgCardHover : Theme.bgCard
                border.color: Theme.cyan

                Text {
                    id: importLbl
                    anchors.centerIn: parent
                    text: qsTr("Import JSON")
                    color: Theme.cyan
                    font.pixelSize: 11
                    font.bold: true
                }

                MouseArea {
                    id: importArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (root.viewModel.importPresetFromPath(presetPathInput.text)) {
                            presetPathInput.text = ""
                        }
                    }
                }
            }
        }

        Text {
            visible: root.viewModel.presetStatusMessage.length > 0
            width: parent.width
            text: root.viewModel.presetStatusMessage
            color: root.viewModel.presetStatusMessage.indexOf("failed") >= 0
                   || root.viewModel.presetStatusMessage.indexOf("Failed") >= 0
                   || root.viewModel.presetStatusMessage.indexOf("Could not") >= 0
                   ? Theme.danger : Theme.cyan
            font.pixelSize: 11
            elide: Text.ElideRight
        }

        // Preset cards grid
        GridView {
            width: parent.width
            height: parent.height - (root.viewModel.presetStatusMessage.length > 0 ? 104 : 84)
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
                            spacing: 6

                            Rectangle {
                                width: modelData.builtin ? parent.width - 54 : parent.width - 86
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
                                width: 48
                                height: 28
                                radius: Theme.radiusSm
                                color: expArea.containsMouse ? Theme.bgCardHover : Theme.bgPanel
                                border.color: Theme.borderStrong

                                Text {
                                    anchors.centerIn: parent
                                    text: qsTr("JSON")
                                    color: Theme.textSecondary
                                    font.pixelSize: 10
                                    font.bold: true
                                }

                                MouseArea {
                                    id: expArea
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        if (presetPathInput.text.trim().length > 0) {
                                            root.viewModel.exportPresetToPath(modelData.id, presetPathInput.text)
                                        } else {
                                            root.pendingExportPresetId = modelData.id
                                            exportPresetDialog.open()
                                        }
                                    }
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
