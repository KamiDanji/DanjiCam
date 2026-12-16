import QtQuick

Item {
    id: root
    property real minValue: 0.0
    property real maxValue: 1.0
    property real value: 0.5
    property real defaultValue: NaN
    property real step: 0.0
    property color fillColor: Theme.accent
    signal moved(real newValue)

    implicitHeight: 20
    implicitWidth: 140

    readonly property real norm: {
        var span = root.maxValue - root.minValue
        if (span <= 0.00001) return 0
        return Math.max(0, Math.min(1, (root.value - root.minValue) / span))
    }

    Rectangle {
        id: track
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: 4
        radius: 2
        color: Theme.borderStrong

        Rectangle {
            width: parent.width * root.norm
            height: parent.height
            radius: 2
            color: root.fillColor
        }
    }

    Rectangle {
        width: 12
        height: 12
        radius: 6
        anchors.verticalCenter: parent.verticalCenter
        x: Math.max(0, Math.min(parent.width - width, parent.width * root.norm - width / 2))
        color: "#ffffff"
        border.color: root.fillColor
        border.width: 2
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        function updateFromX(mx) {
            var t = Math.max(0, Math.min(1, mx / Math.max(1, width)))
            var v = root.minValue + t * (root.maxValue - root.minValue)
            if (root.step > 0) {
                v = Math.round(v / root.step) * root.step
                v = Math.max(root.minValue, Math.min(root.maxValue, v))
            }
            root.moved(v)
        }
        onPressed: function(mouse) { updateFromX(mouse.x) }
        onPositionChanged: function(mouse) { if (pressed) updateFromX(mouse.x) }
        onDoubleClicked: {
            if (!isNaN(root.defaultValue)) {
                root.moved(Math.max(root.minValue, Math.min(root.maxValue, root.defaultValue)))
            }
        }
    }
}
