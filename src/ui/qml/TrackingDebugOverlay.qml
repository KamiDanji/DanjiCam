// Danji Cam — Lightweight Tracking Debug Overlay (M2.6 prep, FR-09/FR-10).
// Loaded lazily via Loader only when showTrackingOverlay is enabled; repaints only on snapshot change.
import QtQuick

Item {
    id: root
    required property var viewModel

    readonly property var snap: root.viewModel.trackingOverlay

    onSnapChanged: overlayCanvas.requestPaint()
    onWidthChanged: overlayCanvas.requestPaint()
    onHeightChanged: overlayCanvas.requestPaint()

    Canvas {
        id: overlayCanvas
        anchors.fill: parent
        renderStrategy: Canvas.Threaded

        // Standard 21-point MediaPipe hand bone topology (wrist + 5 fingers).
        readonly property var handEdges: [
            [0, 1], [1, 2], [2, 3], [3, 4],
            [0, 5], [5, 6], [6, 7], [7, 8],
            [0, 9], [9, 10], [10, 11], [11, 12],
            [0, 13], [13, 14], [14, 15], [15, 16],
            [0, 17], [17, 18], [18, 19], [19, 20],
            [5, 9], [9, 13], [13, 17]
        ]

        // Canonical 33-point BodyPose skeleton connections (BodyJoint indices).
        readonly property var bodyEdges: [
            [11, 12], [11, 23], [12, 24], [23, 24],
            [11, 13], [13, 15], [12, 14], [14, 16],
            [23, 25], [25, 27], [24, 26], [26, 28]
        ]

        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            var s = root.snap
            if (!s) return

            // 1. Body pose skeleton
            if (s.body && s.body.tracked && s.body.points && s.body.points.length >= 29) {
                var bp = s.body.points
                ctx.strokeStyle = "rgba(168, 85, 247, 0.78)"
                ctx.lineWidth = 2.0
                for (var i = 0; i < bodyEdges.length; ++i) {
                    var a = bp[bodyEdges[i][0]]
                    var b = bp[bodyEdges[i][1]]
                    if (a && b && a.c > 0.2 && b.c > 0.2) {
                        ctx.beginPath()
                        ctx.moveTo(a.x * width, a.y * height)
                        ctx.lineTo(b.x * width, b.y * height)
                        ctx.stroke()
                    }
                }
                ctx.fillStyle = "#c084fc"
                for (var j = 0; j < bp.length; ++j) {
                    if (bp[j].c > 0.2) {
                        ctx.beginPath()
                        ctx.arc(bp[j].x * width, bp[j].y * height, 3.0, 0, Math.PI * 2)
                        ctx.fill()
                    }
                }
            }

            // 2. Face bounding box + roll axis
            if (s.face && s.face.tracked) {
                var fx = s.face.x * width
                var fy = s.face.y * height
                var fw = Math.max(24, s.face.width * width)
                var fh = Math.max(24, s.face.height * height)
                var rollRad = (s.face.rollDeg || 0) * Math.PI / 180.0

                ctx.save()
                ctx.translate(fx, fy)
                ctx.rotate(rollRad)
                ctx.strokeStyle = "#38bdf8"
                ctx.lineWidth = 1.8
                ctx.strokeRect(-fw * 0.5, -fh * 0.5, fw, fh)

                // Center crosshair & roll horizon
                ctx.strokeStyle = "rgba(56, 189, 248, 0.75)"
                ctx.lineWidth = 1.2
                ctx.beginPath()
                ctx.moveTo(-fw * 0.25, 0)
                ctx.lineTo(fw * 0.25, 0)
                ctx.moveTo(0, -fh * 0.18)
                ctx.lineTo(0, fh * 0.18)
                ctx.stroke()
                ctx.restore()
            }

            // 3. Hand skeletons (Left = pink, Right = gold)
            function drawHand(handObj, strokeCol, dotCol) {
                if (!handObj || !handObj.tracked || !handObj.points || handObj.points.length < 21) return
                var hp = handObj.points
                ctx.strokeStyle = strokeCol
                ctx.lineWidth = 1.8
                for (var e = 0; e < handEdges.length; ++e) {
                    var p0 = hp[handEdges[e][0]]
                    var p1 = hp[handEdges[e][1]]
                    if (p0 && p1 && p0.c > 0.2 && p1.c > 0.2) {
                        ctx.beginPath()
                        ctx.moveTo(p0.x * width, p0.y * height)
                        ctx.lineTo(p1.x * width, p1.y * height)
                        ctx.stroke()
                    }
                }
                ctx.fillStyle = dotCol
                for (var k = 0; k < hp.length; ++k) {
                    if (hp[k].c > 0.2) {
                        ctx.beginPath()
                        ctx.arc(hp[k].x * width, hp[k].y * height, 2.6, 0, Math.PI * 2)
                        ctx.fill()
                    }
                }
            }
            drawHand(s.leftHand, "rgba(255, 75, 139, 0.85)", "#ff9ed1")
            drawHand(s.rightHand, "rgba(250, 204, 21, 0.85)", "#fde047")
        }
    }

    // Live facial expression meters (bottom-right, visible when face is tracked)
    Rectangle {
        visible: Boolean(root.snap && root.snap.face && root.snap.face.tracked && root.snap.face.expressions)
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 10
        width: 144
        height: exprCol.implicitHeight + 14
        radius: 4
        color: "#cc0e1118"
        border.color: Theme.borderStrong

        Column {
            id: exprCol
            anchors.fill: parent
            anchors.margins: 7
            spacing: 4

            Repeater {
                model: [
                    { key: "smile", label: "Smile", col: Theme.accent },
                    { key: "jaw",   label: "Jaw",   col: Theme.cyan },
                    { key: "brow",  label: "Brow",  col: Theme.warning },
                    { key: "blink", label: "Blink", col: "#c084fc" }
                ]
                delegate: Row {
                    required property var modelData
                    readonly property real val: (root.snap && root.snap.face && root.snap.face.expressions)
                                                ? Number(root.snap.face.expressions[modelData.key] || 0)
                                                : 0
                    spacing: 6
                    Text {
                        width: 34
                        text: modelData.label
                        color: Theme.textSecondary
                        font.pixelSize: 9
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Rectangle {
                        width: 86
                        height: 6
                        radius: 3
                        color: Theme.bgCard
                        anchors.verticalCenter: parent.verticalCenter
                        Rectangle {
                            width: parent.width * Math.max(0, Math.min(1, val))
                            height: parent.height
                            radius: 3
                            color: modelData.col
                        }
                    }
                }
            }
        }
    }

    // Compact tracking telemetry badge (bottom-left)
    Rectangle {
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 10
        height: 24
        width: hudRow.implicitWidth + 16
        radius: 4
        color: "#cc0e1118"
        border.color: (root.viewModel.trackingStateLevel === "error") ? Theme.danger
                      : (((root.snap && root.snap.degraded) || root.viewModel.trackingStateLevel === "warn")
                         ? Theme.warning : Theme.cyan)

        Row {
            id: hudRow
            anchors.centerIn: parent
            spacing: 8

            Rectangle {
                width: 7
                height: 7
                radius: 4
                anchors.verticalCenter: parent.verticalCenter
                color: (root.snap && root.snap.active)
                       ? ((root.snap.degraded) ? Theme.warning : Theme.success)
                       : (root.viewModel.trackingStateLevel === "ok" ? Theme.success
                          : (root.viewModel.trackingStateLevel === "warn" ? Theme.warning
                             : (root.viewModel.trackingStateLevel === "error" ? Theme.danger : Theme.textMuted)))
            }

            Text {
                text: (root.snap && root.snap.active)
                      ? qsTr("Tracking · %1 · %2 ms (p95 %3 ms)")
                        .arg(root.snap.backend || "GPU")
                        .arg(Number(root.snap.latencyMs || 0).toFixed(1))
                        .arg(root.viewModel.trackingLatencyP95Ms.toFixed(1))
                      : (root.viewModel.trackingStateText === "Running"
                         ? qsTr("Tracking · %1 · %2 Hz · %3 ms (p95 %4 ms)")
                           .arg(root.viewModel.trackingProvider.length > 0 ? root.viewModel.trackingProvider : "GPU")
                           .arg(root.viewModel.trackingRateHz.toFixed(1))
                           .arg(root.viewModel.trackingLatencyMs.toFixed(1))
                           .arg(root.viewModel.trackingLatencyP95Ms.toFixed(1))
                         : qsTr("Tracking HUD · %1").arg(root.viewModel.trackingStateText))
                color: Theme.textPrimary
                font.pixelSize: 10
                font.bold: true
                anchors.verticalCenter: parent.verticalCenter
            }

            Text {
                readonly property string activeGesture: (root.snap && root.snap.lastGesture && root.snap.lastGesture.length > 0)
                                                        ? root.snap.lastGesture
                                                        : (root.viewModel.lastGestureLabel || "")
                visible: activeGesture.length > 0
                text: qsTr("· Gesture: %1").arg(activeGesture)
                color: Theme.accent
                font.pixelSize: 10
                font.bold: true
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}
