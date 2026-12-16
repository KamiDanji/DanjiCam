import QtQuick

Rectangle {
    id: root
    required property var viewModel

    function focusSearch() {
        searchInput.forceActiveFocus()
        searchInput.selectAll()
    }

    height: 196
    radius: Theme.radiusLg
    color: Theme.bgPanel
    border.color: Theme.border

    Column {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 10

        // Header + category chips + search box
        Item {
            width: parent.width
            height: 28

            Row {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8

                Text {
                    text: qsTr("Effect Quick-Access Library")
                    color: Theme.textPrimary
                    font.pixelSize: 13
                    font.bold: true
                    anchors.verticalCenter: parent.verticalCenter
                }

                Repeater {
                    model: root.viewModel.categories
                    delegate: Rectangle {
                        required property string modelData
                        readonly property bool active: root.viewModel.selectedCategory === modelData
                        height: 24
                        width: catLbl.implicitWidth + 16
                        radius: 12
                        color: active ? Theme.accentSoft : Theme.bgCard
                        border.color: active ? Theme.accent : Theme.border

                        Text {
                            id: catLbl
                            anchors.centerIn: parent
                            text: modelData
                            color: active ? Theme.accent : Theme.textSecondary
                            font.pixelSize: 11
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.viewModel.selectedCategory = modelData
                        }
                    }
                }
            }

            // Search input
            Rectangle {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 210
                height: 26
                radius: Theme.radiusSm
                color: Theme.bgInput
                border.color: searchInput.activeFocus ? Theme.accent : Theme.border

                TextInput {
                    id: searchInput
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 24
                    verticalAlignment: TextInput.AlignVCenter
                    color: Theme.textPrimary
                    font.pixelSize: 11
                    clip: true
                    text: root.viewModel.searchQuery
                    onTextChanged: root.viewModel.searchQuery = text

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Filter effects (Ctrl+F)...")
                        color: Theme.textMuted
                        font.pixelSize: 11
                        visible: searchInput.text.length === 0
                    }
                }

                Text {
                    visible: searchInput.text.length > 0
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: "x"
                    color: Theme.textMuted
                    font.pixelSize: 11
                    font.bold: true

                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -4
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            root.viewModel.searchQuery = ""
                            searchInput.text = ""
                        }
                    }
                }
            }
        }

        // Horizontal scrollable effect cards
        ListView {
            width: parent.width
            height: parent.height - 38
            orientation: ListView.Horizontal
            spacing: 10
            clip: true
            model: root.viewModel.filteredEffects

            delegate: Rectangle {
                required property var modelData
                width: 210
                height: ListView.view.height
                radius: Theme.radiusMd
                color: cardArea.containsMouse ? Theme.bgCardHover : Theme.bgCard
                border.color: cardArea.containsMouse ? Theme.borderStrong : Theme.border

                MouseArea {
                    id: cardArea
                    anchors.fill: parent
                    hoverEnabled: true
                }

                Column {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 6

                    Row {
                        width: parent.width
                        spacing: 6
                        Rectangle {
                            height: 18
                            width: badgeTxt.implicitWidth + 10
                            radius: 4
                            color: Theme.cyanSoft
                            Text {
                                id: badgeTxt
                                anchors.centerIn: parent
                                text: modelData.category
                                color: Theme.cyan
                                font.pixelSize: 9
                                font.bold: true
                            }
                        }
                        Rectangle {
                            visible: modelData.supportsTrigger
                            height: 18
                            width: trigTxt.implicitWidth + 10
                            radius: 4
                            color: Theme.accentSoft
                            Text {
                                id: trigTxt
                                anchors.centerIn: parent
                                text: "One-Shot"
                                color: Theme.accent
                                font.pixelSize: 9
                                font.bold: true
                            }
                        }
                    }

                    Text {
                        width: parent.width
                        text: modelData.displayName
                        color: Theme.textPrimary
                        font.pixelSize: 12
                        font.bold: true
                        elide: Text.ElideRight
                    }

                    Text {
                        width: parent.width
                        height: 36
                        text: modelData.description
                        color: Theme.textSecondary
                        font.pixelSize: 10
                        wrapMode: Text.WordWrap
                        elide: Text.ElideRight
                    }

                    Rectangle {
                        width: parent.width
                        height: 26
                        radius: Theme.radiusSm
                        color: addArea.containsMouse ? Theme.accent : Theme.bgPanel
                        border.color: Theme.accent

                        Text {
                            anchors.centerIn: parent
                            text: qsTr("+ Add Layer")
                            color: addArea.containsMouse ? "#ffffff" : Theme.accent
                            font.pixelSize: 11
                            font.bold: true
                        }
                        MouseArea {
                            id: addArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.viewModel.addLayer(modelData.typeId)
                        }
                    }
                }
            }
        }
    }
}
