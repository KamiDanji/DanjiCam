import QtQuick

Rectangle {
    id: root
    required property var viewModel

    width: 340
    radius: Theme.radiusLg
    color: Theme.bgPanel
    border.color: Theme.border

    readonly property var blendModes: ["Normal", "Add", "Screen", "Multiply", "Overlay"]
    readonly property var anchorKinds: ["Screen", "Face", "LeftHand", "RightHand", "BodyJoint", "Silhouette"]
    readonly property var colorSwatches: ["#ff4b8b", "#ff9ed1", "#38bdf8", "#a855f7", "#facc15", "#ffffff"]

    Column {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 10

        // Active Layers header + Undo / Redo controls
        Item {
            width: parent.width
            height: 24
            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Active Effects & Layers")
                color: Theme.textPrimary
                font.pixelSize: 13
                font.bold: true
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6

                Rectangle {
                    width: undoTxt.implicitWidth + 12
                    height: 22
                    radius: 4
                    color: root.viewModel.canUndo && undoArea.containsMouse ? Theme.bgCardHover : Theme.bgCard
                    border.color: root.viewModel.canUndo ? Theme.borderStrong : Theme.border
                    opacity: root.viewModel.canUndo ? 1.0 : 0.45

                    Text {
                        id: undoTxt
                        anchors.centerIn: parent
                        text: qsTr("Undo")
                        color: root.viewModel.canUndo ? Theme.textPrimary : Theme.textMuted
                        font.pixelSize: 10
                        font.bold: true
                    }

                    MouseArea {
                        id: undoArea
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: root.viewModel.canUndo
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: root.viewModel.undo()
                    }
                }

                Rectangle {
                    width: redoTxt.implicitWidth + 12
                    height: 22
                    radius: 4
                    color: root.viewModel.canRedo && redoArea.containsMouse ? Theme.bgCardHover : Theme.bgCard
                    border.color: root.viewModel.canRedo ? Theme.borderStrong : Theme.border
                    opacity: root.viewModel.canRedo ? 1.0 : 0.45

                    Text {
                        id: redoTxt
                        anchors.centerIn: parent
                        text: qsTr("Redo")
                        color: root.viewModel.canRedo ? Theme.textPrimary : Theme.textMuted
                        font.pixelSize: 10
                        font.bold: true
                    }

                    MouseArea {
                        id: redoArea
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: root.viewModel.canRedo
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: root.viewModel.redo()
                    }
                }

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("%1").arg(root.viewModel.layers.length)
                    color: Theme.textMuted
                    font.pixelSize: 11
                }
            }
        }

        // Layer stack list (top-to-bottom)
        ListView {
            id: layerList
            width: parent.width
            height: Math.min(230, Math.max(96, parent.height * 0.36))
            spacing: 6
            clip: true
            model: root.viewModel.layers

            delegate: Rectangle {
                required property var modelData
                readonly property bool selected: root.viewModel.selectedLayerId === modelData.id

                width: layerList.width
                height: 62
                radius: Theme.radiusMd
                color: selected ? Theme.bgCardHover : Theme.bgCard
                border.color: selected ? Theme.accent : Theme.border

                MouseArea {
                    anchors.fill: parent
                    onClicked: root.viewModel.selectedLayerId = modelData.id
                }

                Column {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 4

                    Item {
                        width: parent.width
                        height: 20

                        Row {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 8

                            StudioToggle {
                                checked: modelData.enabled
                                anchors.verticalCenter: parent.verticalCenter
                                onToggled: root.viewModel.toggleLayerEnabled(modelData.id)
                            }

                            Text {
                                text: modelData.displayName
                                color: modelData.enabled ? Theme.textPrimary : Theme.textMuted
                                font.pixelSize: 12
                                font.bold: true
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }

                        // Duplicate / Up / Down / Remove actions
                        Row {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 4

                            Rectangle {
                                width: 22; height: 20; radius: 4
                                color: Theme.bgPanel; border.color: Theme.border
                                Text { anchors.centerIn: parent; text: "+"; color: Theme.cyan; font.pixelSize: 11; font.bold: true }
                                MouseArea {
                                    anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.duplicateLayer(modelData.id)
                                }
                            }
                            Rectangle {
                                width: 20; height: 20; radius: 4
                                color: Theme.bgPanel; border.color: Theme.border
                                Text { anchors.centerIn: parent; text: "^"; color: Theme.textSecondary; font.pixelSize: 10 }
                                MouseArea {
                                    anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.moveLayer(modelData.id, -1)
                                }
                            }
                            Rectangle {
                                width: 20; height: 20; radius: 4
                                color: Theme.bgPanel; border.color: Theme.border
                                Text { anchors.centerIn: parent; text: "v"; color: Theme.textSecondary; font.pixelSize: 10 }
                                MouseArea {
                                    anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.moveLayer(modelData.id, 1)
                                }
                            }
                            Rectangle {
                                width: 20; height: 20; radius: 4
                                color: Theme.dangerSoft; border.color: Theme.danger
                                Text { anchors.centerIn: parent; text: "x"; color: Theme.danger; font.pixelSize: 10; font.bold: true }
                                MouseArea {
                                    anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.removeLayer(modelData.id)
                                }
                            }
                        }
                    }

                    Row {
                        spacing: 8
                        Text {
                            text: qsTr("%1 · %2 · %3%")
                                  .arg(modelData.blendMode)
                                  .arg(modelData.anchor)
                                  .arg(Math.round(modelData.opacity * 100))
                            color: Theme.textMuted
                            font.pixelSize: 10
                        }
                    }
                }
            }
        }

        // Divider
        Rectangle {
            width: parent.width
            height: 1
            color: Theme.border
        }

        // Auto-generated VFX Parameter Inspector (driven by ParamSpec)
        Item {
            width: parent.width
            height: 22

            Text {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                text: root.viewModel.selectedLayerInfo.displayName
                      ? qsTr("Inspector · %1").arg(root.viewModel.selectedLayerInfo.displayName)
                      : qsTr("Inspector · Select a Layer")
                color: Theme.textPrimary
                font.pixelSize: 12
                font.bold: true
            }

            Rectangle {
                visible: root.viewModel.selectedLayerId.length > 0
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                height: 20
                width: resetTxt.implicitWidth + 12
                radius: 4
                color: resetArea.containsMouse ? Theme.bgCardHover : Theme.bgCard
                border.color: Theme.borderStrong

                Text {
                    id: resetTxt
                    anchors.centerIn: parent
                    text: qsTr("Reset")
                    color: Theme.textSecondary
                    font.pixelSize: 10
                    font.bold: true
                }

                MouseArea {
                    id: resetArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.viewModel.resetLayerParams(root.viewModel.selectedLayerId)
                }
            }
        }

        Flickable {
            width: parent.width
            height: parent.height - layerList.height - 86
            contentHeight: inspectorCol.implicitHeight + 12
            clip: true

            Column {
                id: inspectorCol
                width: parent.width
                spacing: 10
                visible: root.viewModel.selectedLayerId.length > 0

                // Layer Opacity
                Column {
                    width: parent.width
                    spacing: 4
                    Item {
                        width: parent.width; height: 16
                        Text { anchors.left: parent.left; text: qsTr("Opacity"); color: Theme.textSecondary; font.pixelSize: 11 }
                        Text {
                            anchors.right: parent.right
                            text: Math.round((root.viewModel.selectedLayerInfo.opacity || 0) * 100) + "%"
                            color: Theme.textPrimary; font.pixelSize: 11
                        }
                    }
                    StudioSlider {
                        width: parent.width
                        minValue: 0.0; maxValue: 1.0; step: 0.01; defaultValue: 1.0
                        value: root.viewModel.selectedLayerInfo.opacity !== undefined
                               ? root.viewModel.selectedLayerInfo.opacity : 1.0
                        onMoved: function(v) { root.viewModel.setLayerOpacity(root.viewModel.selectedLayerId, v) }
                    }
                }

                // Blend mode pills
                Column {
                    width: parent.width
                    spacing: 4
                    Text { text: qsTr("Blend Mode"); color: Theme.textSecondary; font.pixelSize: 11 }
                    Flow {
                        width: parent.width
                        spacing: 4
                        Repeater {
                            model: root.blendModes
                            delegate: Rectangle {
                                required property string modelData
                                readonly property bool active: root.viewModel.selectedLayerInfo.blendMode === modelData
                                height: 22; width: bmTxt.implicitWidth + 12; radius: 4
                                color: active ? Theme.accentSoft : Theme.bgCard
                                border.color: active ? Theme.accent : Theme.border
                                Text {
                                    id: bmTxt; anchors.centerIn: parent; text: modelData
                                    color: active ? Theme.accent : Theme.textSecondary; font.pixelSize: 10
                                }
                                MouseArea {
                                    anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.setLayerBlendMode(root.viewModel.selectedLayerId, modelData)
                                }
                            }
                        }
                    }
                }

                // Anchor pills
                Column {
                    width: parent.width
                    spacing: 4
                    Text { text: qsTr("Anchor"); color: Theme.textSecondary; font.pixelSize: 11 }
                    Flow {
                        width: parent.width
                        spacing: 4
                        Repeater {
                            model: root.anchorKinds
                            delegate: Rectangle {
                                required property string modelData
                                readonly property bool active: root.viewModel.selectedLayerInfo.anchor === modelData
                                height: 22; width: anTxt.implicitWidth + 12; radius: 4
                                color: active ? Theme.cyanSoft : Theme.bgCard
                                border.color: active ? Theme.cyan : Theme.border
                                Text {
                                    id: anTxt; anchors.centerIn: parent; text: modelData
                                    color: active ? Theme.cyan : Theme.textSecondary; font.pixelSize: 10
                                }
                                MouseArea {
                                    anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.setLayerAnchor(root.viewModel.selectedLayerId, modelData)
                                }
                            }
                        }
                    }
                }

                // Dynamic ParamSpec controls
                Repeater {
                    model: root.viewModel.selectedLayerParams
                    delegate: Column {
                        required property var modelData
                        width: inspectorCol.width
                        spacing: 4

                        Item {
                            width: parent.width
                            height: 16
                            Text {
                                anchors.left: parent.left
                                text: modelData.displayName
                                color: Theme.textSecondary
                                font.pixelSize: 11
                            }
                            Text {
                                anchors.right: parent.right
                                visible: modelData.widgetType === "float" || modelData.widgetType === "int"
                                text: modelData.widgetType === "int"
                                      ? Math.round(Number(modelData.value)).toString()
                                      : Number(modelData.value).toFixed(2)
                                color: Theme.textPrimary
                                font.pixelSize: 11
                            }
                        }

                        // Numeric slider (float / int; double-click resets to default)
                        StudioSlider {
                            visible: modelData.widgetType === "float" || modelData.widgetType === "int"
                            width: parent.width
                            minValue: modelData.min
                            maxValue: modelData.max
                            step: modelData.step
                            defaultValue: Number(modelData.defaultValue)
                            value: Number(modelData.value)
                            onMoved: function(v) {
                                root.viewModel.setLayerParam(root.viewModel.selectedLayerId, modelData.id, v)
                            }
                        }

                        // Boolean toggle
                        StudioToggle {
                            visible: modelData.widgetType === "bool"
                            checked: Boolean(modelData.value)
                            onToggled: root.viewModel.setLayerParam(
                                root.viewModel.selectedLayerId, modelData.id, !Boolean(modelData.value))
                        }

                        // Color swatch row + custom #RRGGBB hex input
                        Row {
                            id: colorRow
                            property string paramId: modelData.id
                            property string paramHex: String(modelData.value)
                            visible: modelData.widgetType === "color"
                            spacing: 6

                            Repeater {
                                model: root.colorSwatches
                                delegate: Rectangle {
                                    required property string modelData
                                    width: 22; height: 22; radius: 11
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: modelData
                                    border.color: "#ffffff"
                                    border.width: (colorRow.paramHex.toLowerCase() === modelData) ? 2 : 0
                                    MouseArea {
                                        anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                        onClicked: root.viewModel.setLayerParam(
                                            root.viewModel.selectedLayerId,
                                            colorRow.paramId, modelData)
                                    }
                                }
                            }

                            Rectangle {
                                width: 76
                                height: 22
                                radius: 4
                                anchors.verticalCenter: parent.verticalCenter
                                color: Theme.bgInput
                                border.color: hexInput.activeFocus ? Theme.accent : Theme.border

                                TextInput {
                                    id: hexInput
                                    anchors.fill: parent
                                    anchors.leftMargin: 6
                                    anchors.rightMargin: 6
                                    verticalAlignment: TextInput.AlignVCenter
                                    color: Theme.textPrimary
                                    font.pixelSize: 10
                                    font.family: "Consolas"
                                    maximumLength: 7
                                    text: colorRow.paramHex
                                    onEditingFinished: {
                                        var candidate = text.trim()
                                        if (/^#[0-9a-fA-F]{6}$/.test(candidate)) {
                                            root.viewModel.setLayerParam(
                                                root.viewModel.selectedLayerId,
                                                colorRow.paramId, candidate)
                                        } else {
                                            text = colorRow.paramHex
                                        }
                                    }
                                }
                            }
                        }

                        // Enum selector
                        Flow {
                            visible: modelData.widgetType === "enum"
                            width: parent.width
                            spacing: 4
                            Repeater {
                                model: modelData.enumOptions
                                delegate: Rectangle {
                                    required property string modelData
                                    readonly property bool active: String(parent.parent.modelData.value) === modelData
                                    height: 22; width: optTxt.implicitWidth + 12; radius: 4
                                    color: active ? Theme.accentSoft : Theme.bgCard
                                    border.color: active ? Theme.accent : Theme.border
                                    Text {
                                        id: optTxt; anchors.centerIn: parent; text: modelData
                                        color: active ? Theme.accent : Theme.textSecondary; font.pixelSize: 10
                                    }
                                    MouseArea {
                                        anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                        onClicked: root.viewModel.setLayerParam(
                                            root.viewModel.selectedLayerId,
                                            parent.parent.modelData.id, modelData)
                                    }
                                }
                            }
                        }

                        // Imported asset picker (for ParamHint::AssetImage, e.g. Custom Sprite)
                        Flow {
                            visible: modelData.widgetType === "asset"
                            width: parent.width
                            spacing: 4

                            Rectangle {
                                readonly property bool active: String(parent.parent.modelData.value).length === 0
                                height: 22; width: noneAssetTxt.implicitWidth + 12; radius: 4
                                color: active ? Theme.accentSoft : Theme.bgCard
                                border.color: active ? Theme.accent : Theme.border
                                Text {
                                    id: noneAssetTxt; anchors.centerIn: parent; text: qsTr("None")
                                    color: active ? Theme.accent : Theme.textSecondary; font.pixelSize: 10
                                }
                                MouseArea {
                                    anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: root.viewModel.setLayerParam(
                                        root.viewModel.selectedLayerId,
                                        parent.parent.modelData.id, "")
                                }
                            }

                            Repeater {
                                model: root.viewModel.importedAssets
                                delegate: Rectangle {
                                    required property var modelData
                                    readonly property bool active: String(parent.parent.modelData.value) === modelData.id
                                    height: 22; width: Math.min(140, assetOptTxt.implicitWidth + 12); radius: 4
                                    color: active ? Theme.cyanSoft : Theme.bgCard
                                    border.color: active ? Theme.cyan : Theme.border
                                    Text {
                                        id: assetOptTxt; anchors.centerIn: parent; text: modelData.name
                                        width: parent.width - 8; elide: Text.ElideRight; horizontalAlignment: Text.AlignHCenter
                                        color: active ? Theme.cyan : Theme.textSecondary; font.pixelSize: 10
                                    }
                                    MouseArea {
                                        anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                        onClicked: root.viewModel.setLayerParam(
                                            root.viewModel.selectedLayerId,
                                            parent.parent.modelData.id, modelData.id)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
