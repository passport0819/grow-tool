import QtQuick
import QtQuick.Controls

// When each strain is ripe, on the time axis of the curves: a full bar for the
// breeder's window, and an open, dashed one for the days after it.
Item {
    id: root
    property int viewFrom: 0
    property int viewTo: 100
    property color color: theme.accent
    property var nameOf: index => ""
    // As in PlanChart, so that the days line up.
    readonly property int axisLeft: 40
    readonly property real perDay: (width - axisLeft - 6) / Math.max(1, viewTo - viewFrom)
    readonly property int lateDays: climate.lateDays
    // Only strains with a length have a bar.
    readonly property var bars: climate.strains.map((s, i) => ({
        name: nameOf(i),
        from: s.minDays > 0 && s.maxDays > 0 ? Math.min(s.minDays, s.maxDays) : Math.max(s.minDays, s.maxDays),
        to: Math.max(s.minDays, s.maxDays)
    })).filter(b => b.to > 0)
    function xFor(day) { return axisLeft + (day - viewFrom) * perDay }

    implicitHeight: bars.length * 24
    visible: { plan.revision; return bars.some(b => plan.bloomAt + b.from < viewTo) }

    Repeater {
        model: root.bars.length
        delegate: Item {
            id: bar
            required property int index
            readonly property var entry: root.bars[index] ?? { name: "", from: 0, to: 0 }
            readonly property real start: root.xFor(plan.bloomAt + entry.from)
            // Both ends count in full.
            readonly property real end: root.xFor(plan.bloomAt + entry.to + 1)
            readonly property real lateEnd: end + root.lateDays * root.perDay
            objectName: "harvest:" + index
            y: index * 24 + 2
            width: root.width
            height: 20
            Accessible.role: Accessible.StaticText
            Accessible.name: qsTr("%1: ripe from day %2 to %3 of flowering, often up to %4 days later")
                .arg(entry.name).arg(entry.from + 1).arg(entry.to + 1).arg(root.lateDays)

            Rectangle {
                objectName: "ripe"
                x: bar.start
                width: bar.end - bar.start
                height: parent.height
                radius: Math.min(4, theme.radius)
                color: win.tint(root.color, 0.65)
            }
            Canvas {
                id: late
                objectName: "late"
                x: bar.end
                width: Math.max(1, bar.lateEnd - bar.end)
                height: parent.height
                onWidthChanged: requestPaint()
                Connections { target: root; function onColorChanged() { late.requestPaint() } }
                onPaint: {
                    const c = getContext("2d")
                    c.reset()
                    c.fillStyle = win.tint(root.color, 0.15)
                    c.fillRect(0, 0, width, height)
                    c.strokeStyle = root.color
                    c.setLineDash([3, 3])
                    c.strokeRect(0.5, 0.5, width - 1, height - 1)
                }
            }
            PlainLabel {
                x: Math.max(0, bar.start - width - 6)
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, Math.max(0, bar.start - 6))
                elide: Text.ElideRight
                font.pixelSize: 11
                text: bar.entry.name
            }
        }
    }
}
