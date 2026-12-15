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

        Text {
            text: qsTr("Custom Asset Library (FR-13)")
            color: Theme.textPrimary
            font.pixelSize: 15
            font.bold: true
        }

        Text {
            text: qsTr("Import local PNG, JPG, WebP, or DDS textures (max 4096x4096, <= 16 MB). All assets stay local and upload to GPU memory on load.")
            color: Theme.textSecondary
            font.pixelSize: 11
        }

        // File path import bar
        Row {
            width: parent.width
            spacing: 10

            Rectangle {
                width: parent.width - 150
                height: 34
                radius: Theme.radiusSm
                color: Theme.bgInput
                border.color: assetPathInput.activeFocus ? Theme.accent : Theme.border

                TextInput {
                    id: assetPathInput
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    verticalAlignment: TextInput.AlignVCenter
                    color: Theme.textPrimary
                    font.pixelSize: 12
                    clip: true

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("C:\\path\\to\\custom_heart_sprite.png")
                        color: Theme.textMuted
                        font.pixelSize: 12
                        visible: assetPathInput.text.length === 0
                    }
                }
            }

            Rectangle {
                width: 140
                height: 34
                radius: Theme.radiusSm
                color: importArea.containsMouse ? "#ff649b" : Theme.accent

                Text {
                    anchors.centerIn: parent
                    text: qsTr("+ Import Asset")
                    color: "#ffffff"
                    font.pixelSize: 12
                    font.bold: true
                }

                MouseArea {
                    id: importArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        if (root.viewModel.importAssetFromPath(assetPathInput.text)) {
                            assetPathInput.text = ""
                        }
                    }
                }
            }
        }

        // Validation error banner
        Rectangle {
            visible: root.viewModel.assetImportError.length > 0
            width: parent.width
            height: 30
            radius: Theme.radiusSm
            color: Theme.dangerSoft
            border.color: Theme.danger

            Text {
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                anchors.leftMargin: 12
                text: root.viewModel.assetImportError
                color: Theme.danger
                font.pixelSize: 11
            }
        }

        // Imported asset list
        ListView {
            width: parent.width
            height: parent.height - 140
            spacing: 8
            clip: true
            model: root.viewModel.importedAssets

            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                height: 54
                radius: Theme.radiusMd
                color: Theme.bgCard
                border.color: Theme.border

                Row {
                    anchors.left: parent.left
                    anchors.leftMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 12

                    Rectangle {
                        width: 44
                        height: 26
                        radius: 4
                        color: Theme.cyanSoft
                        anchors.verticalCenter: parent.verticalCenter
                        Text {
                            anchors.centerIn: parent
                            text: modelData.format
                            color: Theme.cyan
                            font.pixelSize: 10
                            font.bold: true
                        }
                    }

                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 2
                        Text {
                            text: modelData.name
                            color: Theme.textPrimary
                            font.pixelSize: 12
                            font.bold: true
                        }
                        Text {
                            text: qsTr("%1 · %2 KB · ID: %3")
                                  .arg(modelData.dimensions)
                                  .arg(modelData.sizeKb)
                                  .arg(modelData.id)
                            color: Theme.textMuted
                            font.pixelSize: 10
                        }
                    }
                }

                Rectangle {
                    visible: !modelData.builtin
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    width: 68
                    height: 26
                    radius: Theme.radiusSm
                    color: Theme.dangerSoft
                    border.color: Theme.danger

                    Text {
                        anchors.centerIn: parent
                        text: qsTr("Remove")
                        color: Theme.danger
                        font.pixelSize: 10
                        font.bold: true
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.viewModel.removeAsset(modelData.id)
                    }
                }
            }
        }
    }
}
