// M0 shell window. The studio UI is owned by Antigravity (src/ui, M5).
import QtQuick

Window {
    id: root

    required property string versionText
    required property string buildText
    required property string adapterText

    width: 640
    height: 360
    visible: false  // shown from C++ after the RHI probe is connected
    title: qsTr("Danji Cam")
    color: "#15161a"

    Column {
        anchors.centerIn: parent
        spacing: 12

        Text {
            text: qsTr("Danji Cam")
            color: "#f2f2f2"
            font.pixelSize: 32
            font.bold: true
        }
        Text {
            text: qsTr("Version %1 · built %2").arg(root.versionText).arg(root.buildText)
            color: "#a0a3ab"
            font.pixelSize: 14
        }
        Text {
            text: qsTr("Engine GPU: %1").arg(root.adapterText)
            color: "#a0a3ab"
            font.pixelSize: 14
        }
        Text {
            text: qsTr("M0 foundation: no camera or effects yet.")
            color: "#6b6e76"
            font.pixelSize: 12
        }
    }
}
