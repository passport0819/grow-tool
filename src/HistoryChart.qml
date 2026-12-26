import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Lines of readings over time that share one unit: the last `hours` hours up
// to now, a legend with low, average and high below. Pointing at the chart
// sets hoverTime, which every chart of the page shows as a line with the
// readings at that moment.
ColumnLayout {
    id: root
    // [{key, name, color, dash (0 solid, 1 dashed, 2 dotted, 3 dash-dot), points: [[time ms, value], ...],
    //   stats: {min, max, mean, count}}]
    property var series: []
    property real hours: 24
    property int decimals: 1
    // The average may need one more digit (fan levels are whole numbers).
    property int meanDecimals: decimals
    property string unit: ""
    // A fixed range (fan levels 0..10); NaN lets the readings decide.
    property real fixedLow: NaN
    property real fixedHigh: NaN
    property real plotHeight: 170
    // Levels that jump (fan speeds) are drawn as steps, not slopes.
    property bool stepped: false
    // One point a day: [noon ms, mean, after a missing day, low, high], with
    // the span from low to high shaded behind the line.
    property bool daily: false
    // For fingers, which cannot point: a tap or a drag to the side puts the
    // line there and it stays; a tap on the line takes it away.
    property bool touch: false
    // Shared between the charts of a page; NaN when the pointer is elsewhere.
    property real hoverTime: NaN
    signal hoverRequested(real time)
    spacing: 6

    property real now: Date.now()
    readonly property var extent: {
        if (!isNaN(fixedLow) && !isNaN(fixedHigh))
            return [fixedLow, fixedHigh]
        let low = Infinity, high = -Infinity
        for (const s of series)
            for (const p of s.points) {
                low = Math.min(low, daily ? p[3] : p[1])
                high = Math.max(high, daily ? p[4] : p[1])
            }
        if (!isFinite(low))
            return [0, 1]
        // Some room above and below, and never a flat zero-height range.
        const pad = Math.max((high - low) * 0.1, Math.pow(10, -decimals))
        // One fixed end alone holds too, e.g. light never below zero.
        return [isNaN(fixedLow) ? low - pad : Math.min(fixedLow, low),
                isNaN(fixedHigh) ? high + pad : Math.max(fixedHigh, high)]
    }
    readonly property bool empty: {
        for (const s of series)
            if (s.points.length > 0)
                return false
        return true
    }

    readonly property int axisLeft: 44
    readonly property int axisBottom: 20

    function xFor(t) { return axisLeft + (t - (now - hours * 3600000)) / (hours * 3600000) * (plot.width - axisLeft - 4) }
    function timeFor(x) { return now - hours * 3600000 + (x - axisLeft) / (plot.width - axisLeft - 4) * hours * 3600000 }
    function yFor(v) { return (1 - (v - extent[0]) / (extent[1] - extent[0])) * (plot.height - axisBottom - 4) + 4 }

    function timeLabel(t) {
        translator.language
        const d = new Date(t)
        return hours > 48 ? d.toLocaleDateString(Qt.locale(), "d.M.") : d.toLocaleTimeString(Qt.locale(), "HH:mm")
    }

    // The reading of a line closest to time t, or null when none lies within
    // the spacing of its points (a gap in the recording shows no value).
    function pointAt(points, t) {
        if (isNaN(t) || points.length === 0)
            return null
        let lo = 0, hi = points.length - 1
        while (lo < hi) {
            const mid = (lo + hi) >> 1
            if (points[mid][0] < t)
                lo = mid + 1
            else
                hi = mid
        }
        let best = points[lo]
        if (lo > 0 && Math.abs(points[lo - 1][0] - t) < Math.abs(best[0] - t))
            best = points[lo - 1]
        const spacing = daily ? 43200000 : Math.max(hours * 3600000 / 400, 600000)
        return Math.abs(best[0] - t) <= spacing ? best : null
    }

    function dashFor(dash) {
        return dash === 1 ? [6, 4] : dash === 2 ? [1.5, 3.5] : dash === 3 ? [7, 3, 1.5, 3] : []
    }

    onSeriesChanged: { now = Date.now(); canvas.requestPaint() }
    onHoverTimeChanged: canvas.requestPaint()

    Connections {
        target: theme
        function onChanged() { canvas.requestPaint() }
    }

    Item {
        id: plot
        Layout.fillWidth: true
        Layout.preferredHeight: root.plotHeight
        function inside(x) { return Math.max(root.axisLeft, Math.min(width - 4, x)) }
        onWidthChanged: canvas.requestPaint()
        onHeightChanged: canvas.requestPaint()

        Canvas {
            id: canvas
            anchors.fill: parent
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = win.tint(theme.foreground, 0.12)
                ctx.lineWidth = 1
                for (let i = 0; i <= 2; ++i) {
                    const y = 4 + i * (height - root.axisBottom - 4) / 2
                    ctx.beginPath()
                    ctx.moveTo(root.axisLeft, y)
                    ctx.lineTo(width - 4, y)
                    ctx.stroke()
                }
                for (const s of root.series) {
                    if (s.points.length === 0)
                        continue
                    if (root.daily) {
                        ctx.fillStyle = win.tint(s.color, 0.15)
                        for (let from = 0; from < s.points.length;) {
                            let to = from + 1
                            while (to < s.points.length && !s.points[to][2])
                                ++to
                            const run = s.points.slice(from, to)
                            ctx.beginPath()
                            for (const p of run)
                                ctx.lineTo(root.xFor(p[0]), root.yFor(p[4]))
                            for (const p of run.reverse())
                                ctx.lineTo(root.xFor(p[0]), root.yFor(p[3]))
                            ctx.closePath()
                            ctx.fill()
                            from = to
                        }
                    }
                    ctx.strokeStyle = s.color
                    ctx.lineWidth = 2
                    ctx.setLineDash(root.dashFor(s.dash))
                    ctx.beginPath()
                    let previous = null, previousY = 0
                    for (const p of s.points) {
                        const x = root.xFor(p[0]), y = root.yFor(p[1])
                        // A hole in the recording breaks the line
                        // (History::series marks the point after it).
                        if (previous === null || p[2]) {
                            ctx.moveTo(x, y)
                        } else {
                            if (root.stepped)
                                ctx.lineTo(x, previousY)
                            ctx.lineTo(x, y)
                        }
                        previous = p[0]
                        previousY = y
                    }
                    ctx.stroke()
                    ctx.setLineDash([])
                    if (s.points.length === 1) {
                        const p = s.points[0]
                        ctx.fillStyle = s.color
                        ctx.beginPath()
                        ctx.arc(root.xFor(p[0]), root.yFor(p[1]), 3, 0, 2 * Math.PI)
                        ctx.fill()
                    }
                }
                if (isNaN(root.hoverTime))
                    return
                const hx = root.xFor(root.hoverTime)
                if (hx < root.axisLeft || hx > width - 4)
                    return
                ctx.strokeStyle = win.tint(theme.foreground, 0.45)
                ctx.lineWidth = 1
                ctx.beginPath()
                ctx.moveTo(hx, 4)
                ctx.lineTo(hx, height - root.axisBottom)
                ctx.stroke()
                for (const s of root.series) {
                    const p = root.pointAt(s.points, root.hoverTime)
                    if (!p)
                        continue
                    ctx.fillStyle = s.color
                    ctx.strokeStyle = theme.background
                    ctx.lineWidth = 2
                    ctx.beginPath()
                    ctx.arc(root.xFor(p[0]), root.yFor(p[1]), 4, 0, 2 * Math.PI)
                    ctx.fill()
                    ctx.stroke()
                }
            }
        }

        MouseArea {
            anchors.fill: parent
            anchors.leftMargin: root.axisLeft
            enabled: !root.touch
            hoverEnabled: !root.touch
            acceptedButtons: Qt.NoButton
            onPositionChanged: mouse => root.hoverRequested(root.timeFor(mouse.x + root.axisLeft))
            onExited: root.hoverRequested(NaN)
        }
        TapHandler {
            enabled: root.touch
            onTapped: point => {
                const x = plot.inside(point.position.x)
                const there = !isNaN(root.hoverTime) && Math.abs(root.xFor(root.hoverTime) - x) < 12
                root.hoverRequested(there ? NaN : root.timeFor(x))
            }
        }
        // To the side only: up and down scrolls the page.
        DragHandler {
            enabled: root.touch
            target: null
            yAxis.enabled: false
            onCentroidChanged: if (active) root.hoverRequested(root.timeFor(plot.inside(centroid.position.x)))
        }

        Repeater {
            model: 3
            delegate: PlainLabel {
                required property int index
                x: 0
                width: root.axisLeft - 6
                horizontalAlignment: Text.AlignRight
                y: 4 + index * (plot.height - root.axisBottom - 4) / 2 - height / 2
                font.pixelSize: 11
                color: theme.muted
                text: win.fmt(root.extent[1] - index * (root.extent[1] - root.extent[0]) / 2, root.decimals)
            }
        }

        PlainLabel {
            x: root.axisLeft
            y: plot.height - root.axisBottom + 4
            font.pixelSize: 11
            color: theme.muted
            text: root.timeLabel(root.now - root.hours * 3600000)
        }
        PlainLabel {
            anchors.right: parent.right
            anchors.rightMargin: 4
            y: plot.height - root.axisBottom + 4
            font.pixelSize: 11
            color: theme.muted
            text: root.unit
        }
        PlainLabel {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.horizontalCenterOffset: root.axisLeft / 2
            y: plot.height - root.axisBottom + 4
            font.pixelSize: 11
            color: theme.muted
            text: root.timeLabel(root.now - root.hours * 1800000)
        }

        PlainLabel {
            visible: root.empty
            anchors.centerIn: parent
            anchors.horizontalCenterOffset: root.axisLeft / 2
            color: theme.muted
            text: qsTr("No readings in this time yet.")
        }

        // Time and readings at the pointer.
        Rectangle {
            id: tip
            objectName: "historyTip"
            readonly property real lineX: root.xFor(root.hoverTime)
            visible: !isNaN(root.hoverTime) && !root.empty && lineX >= root.axisLeft && lineX <= plot.width - 4
            // Beside the line; where neither side has the room, over it.
            x: Math.max(0, Math.min(plot.width - width, lineX + 10 + width > plot.width ? lineX - 10 - width : lineX + 10))
            y: 6
            width: tipColumn.implicitWidth + 16
            height: tipColumn.implicitHeight + 10
            radius: Math.min(6, theme.radius)
            color: theme.surface
            border.color: win.tint(theme.foreground, 0.15)

            Column {
                id: tipColumn
                x: 8
                y: 5
                spacing: 2
                PlainLabel {
                    font.pixelSize: 11
                    color: theme.muted
                    text: {
                        translator.language
                        const d = new Date(root.hoverTime)
                        if (root.daily)
                            return d.toLocaleDateString(Qt.locale(), "d.M.")
                        return root.hours > 24 ? d.toLocaleString(Qt.locale(), "d.M. HH:mm") : d.toLocaleTimeString(Qt.locale(), "HH:mm")
                    }
                }
                Repeater {
                    model: root.series
                    delegate: PlainLabel {
                        required property var modelData
                        readonly property var point: root.pointAt(modelData.points, root.hoverTime)
                        font.pixelSize: 12
                        color: theme.foreground
                        text: modelData.name + ": " + (point ? win.fmt(point[1], root.meanDecimals)
                                    + (root.daily && point[4] > point[3] ? " (" + win.fmt(point[3], root.decimals) + "–" + win.fmt(point[4], root.decimals) + ")" : "")
                                    + " " + root.unit : "–")
                    }
                }
            }
        }
    }

    // Legend: line, name, low · average · high of the shown time.
    Repeater {
        model: root.series
        delegate: RowLayout {
            required property var modelData
            Layout.fillWidth: true
            Layout.leftMargin: root.axisLeft
            spacing: 8
            Canvas {
                implicitWidth: 30
                implicitHeight: 10
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    ctx.strokeStyle = modelData.color
                    ctx.lineWidth = 2
                    ctx.setLineDash(root.dashFor(modelData.dash))
                    ctx.beginPath()
                    ctx.moveTo(0, 5)
                    ctx.lineTo(30, 5)
                    ctx.stroke()
                }
            }
            PlainLabel {
                text: modelData.name
                color: theme.foreground
                font.pixelSize: 12
            }
            PlainLabel {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideLeft
                font.pixelSize: 12
                color: theme.muted
                text: modelData.stats.count > 0
                      ? qsTr("low %1 · avg %2 · high %3")
                            .arg(win.fmt(modelData.stats.min, root.decimals))
                            .arg(win.fmt(modelData.stats.mean, root.meanDecimals))
                            .arg(win.fmt(modelData.stats.max, root.decimals)) + " " + root.unit
                      : qsTr("no readings")
            }
        }
    }
}
