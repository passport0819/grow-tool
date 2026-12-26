import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One reading in large, with its last 24 hours as a small line. A tap opens
// its history.
Item {
    id: root
    property string name
    // A word on it, in the warning colour when it is off.
    property string note: ""
    property bool off: false
    property string number
    property string unit
    property color lineColor: theme.accent
    // [[time, value, after a hole], ...]
    property var points: []
    signal opened()

    Layout.fillWidth: true
    implicitHeight: 76
    Accessible.role: Accessible.Button
    Accessible.name: name + " " + number + " " + unit
    Accessible.onPressAction: opened()

    RowLayout {
        anchors.fill: parent
        spacing: 12
        ColumnLayout {
            Layout.preferredWidth: 104
            Layout.maximumWidth: 104
            spacing: 2
            PlainLabel { Layout.fillWidth: true; text: root.name; color: theme.muted; font.pixelSize: 14; wrapMode: Text.Wrap }
            PlainLabel {
                Layout.fillWidth: true
                visible: root.note !== ""
                text: root.note
                font.pixelSize: 12
                wrapMode: Text.Wrap
                color: root.off ? theme.warning : theme.muted
            }
        }
        Canvas {
            id: line
            Layout.fillWidth: true
            Layout.preferredHeight: 40
            readonly property var points: root.points
            onPointsChanged: requestPaint()
            onWidthChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                if (points.length < 2)
                    return
                let low = Infinity, high = -Infinity
                for (const p of points) {
                    low = Math.min(low, p[1])
                    high = Math.max(high, p[1])
                }
                const now = Date.now(), day = 86400000, range = Math.max(high - low, 1e-6)
                ctx.strokeStyle = root.lineColor
                ctx.lineWidth = 2
                ctx.lineJoin = "round"
                ctx.beginPath()
                points.forEach((p, i) => {
                    const x = 1 + (1 - (now - p[0]) / day) * (width - 2), y = high === low ? height / 2 : 2 + (high - p[1]) / range * (height - 4)
                    if (i === 0 || p[2])
                        ctx.moveTo(x, y)
                    else
                        ctx.lineTo(x, y)
                })
                ctx.stroke()
            }
        }
        Row {
            Layout.preferredWidth: 112
            Layout.maximumWidth: 112
            layoutDirection: Qt.RightToLeft
            spacing: 4
            PlainLabel { anchors.baseline: number.baseline; text: root.unit; font.pixelSize: 14; color: theme.muted }
            PlainLabel { id: number; text: root.number; font.pixelSize: 32; font.weight: Font.Medium; color: theme.foreground }
        }
    }
    TapHandler { onTapped: root.opened() }
}
