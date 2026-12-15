// Danji Cam — Desktop Studio Shell (Qt 6 Quick on D3D11 RHI, ADR-0008).
import QtQuick

Window {
    id: root
    required property var viewModel

    width: 1380
    height: 840
    minimumWidth: 1080
    minimumHeight: 680
    visible: false  // shown from C++ after the RHI probe is connected
    title: qsTr("Danji Cam Studio")
    color: Theme.bgBase

    // Emergency clean-camera output shortcut (Ctrl+Alt+0, ARCHITECTURE §7.3).
    Shortcut {
        sequence: "Ctrl+Alt+0"
        onActivated: root.viewModel.toggleCleanOutput()
    }

    Column {
        anchors.fill: parent

        TopStatusBar {
            width: parent.width
            viewModel: root.viewModel
        }

        Row {
            width: parent.width
            height: parent.height - 54

            SidebarNav {
                height: parent.height
                viewModel: root.viewModel
            }

            // Main workspace: Center (Live Preview + Effect Quick-Access) + Right (Active Layers & Inspector)
            Item {
                width: parent.width - 76
                height: parent.height

                Row {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 12

                    Column {
                        width: parent.width - 352
                        height: parent.height
                        spacing: 12

                        PreviewCanvas {
                            width: parent.width
                            height: parent.height - 208
                            viewModel: root.viewModel
                        }

                        EffectLibraryPanel {
                            width: parent.width
                            viewModel: root.viewModel
                        }
                    }

                    ActiveLayersPanel {
                        height: parent.height
                        viewModel: root.viewModel
                    }
                }
            }
        }
    }
}
