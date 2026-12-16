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

    // Pause preview GPU work when minimized during gaming (FR-17, docs/api/app.md).
    onVisibilityChanged: root.viewModel.setPreviewEnabled(visibility !== Window.Minimized)

    // Emergency clean-camera output shortcut (Ctrl+Alt+0, ARCHITECTURE §7.3).
    Shortcut {
        sequence: root.viewModel.emergencyHotkeyDisplay
        onActivated: root.viewModel.toggleCleanOutput()
    }

    // Studio layer-stack Undo / Redo / Duplicate shortcuts.
    Shortcut {
        sequence: StandardKey.Undo
        onActivated: root.viewModel.undo()
    }
    Shortcut {
        sequence: StandardKey.Redo
        onActivated: root.viewModel.redo()
    }
    Shortcut {
        sequence: "Ctrl+D"
        onActivated: {
            if (root.viewModel.selectedLayerId.length > 0) {
                root.viewModel.duplicateLayer(root.viewModel.selectedLayerId)
            }
        }
    }
    Shortcut {
        sequence: StandardKey.Find
        onActivated: {
            root.viewModel.theaterMode = false
            root.viewModel.activeNav = "studio"
            effectLibraryPanel.focusSearch()
        }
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

            // Main workspace switched by SidebarNav (studio, effects, layers, presets, assets, settings).
            Item {
                width: parent.width - 76
                height: parent.height

                // 1. Studio / Effects / Layers live composition workspace
                Row {
                    visible: root.viewModel.activeNav === "studio"
                             || root.viewModel.activeNav === "effects"
                             || root.viewModel.activeNav === "layers"
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 12

                    Column {
                        width: root.viewModel.theaterMode
                               ? parent.width
                               : (root.viewModel.activeNav === "layers"
                                  ? parent.width - 432
                                  : parent.width - 352)
                        height: parent.height
                        spacing: 12

                        PreviewCanvas {
                            width: parent.width
                            height: root.viewModel.theaterMode
                                    ? parent.height
                                    : (root.viewModel.activeNav === "effects"
                                       ? parent.height - 272
                                       : parent.height - 208)
                            viewModel: root.viewModel
                        }

                        EffectLibraryPanel {
                            id: effectLibraryPanel
                            visible: !root.viewModel.theaterMode
                            width: parent.width
                            height: root.viewModel.activeNav === "effects" ? 260 : 196
                            viewModel: root.viewModel
                        }
                    }

                    ActiveLayersPanel {
                        visible: !root.viewModel.theaterMode
                        width: root.viewModel.activeNav === "layers" ? 420 : 340
                        height: parent.height
                        viewModel: root.viewModel
                    }
                }

                // 2. Gesture Mappings view (FR-10, FR-12; excludes Emergency Clean per ADR-0010)
                Row {
                    visible: root.viewModel.activeNav === "gestures"
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 12

                    GesturesView {
                        width: parent.width * 0.56
                        height: parent.height
                        viewModel: root.viewModel
                    }

                    PreviewCanvas {
                        width: parent.width - parent.width * 0.56 - 12
                        height: parent.height
                        viewModel: root.viewModel
                    }
                }

                // 3. Presets view (with live preview alongside)
                Row {
                    visible: root.viewModel.activeNav === "presets"
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 12

                    PresetsView {
                        width: parent.width * 0.56
                        height: parent.height
                        viewModel: root.viewModel
                    }

                    PreviewCanvas {
                        width: parent.width - parent.width * 0.56 - 12
                        height: parent.height
                        viewModel: root.viewModel
                    }
                }

                // 3. Custom Asset Importer view (FR-13)
                AssetsView {
                    visible: root.viewModel.activeNav === "assets"
                    anchors.fill: parent
                    anchors.margins: 12
                    viewModel: root.viewModel
                }

                // 4. Camera & Emergency Hotkey Settings view (FR-06, FR-07, EM-03)
                SettingsView {
                    visible: root.viewModel.activeNav === "settings"
                    anchors.fill: parent
                    anchors.margins: 12
                    viewModel: root.viewModel
                }
            }
        }
    }
}
