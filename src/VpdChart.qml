import QtQuick
import QtQuick.Controls

// The spreadsheet's VPD chart: air temperature 10–45 °C down, humidity
// 100–0 % across, each cell shaded by its zone. The ring marks the current
// climate; a click takes the cell's temperature and humidity.
Item {
    id: root
    property var zoneColor
    // False while the page follows the controller: a click must not
    // replace the live values.
    property bool pickable: true
    // A finger hovers over nothing: it reads the chart from the moment it is
    // put down, and the page does not scroll under it.
    property bool touch: false
    // What the chart is seen through; what is read stays inside.
    property Item viewport: null

    // Where the tent's air has been in the last 24 hours (History::trail).
    readonly property var trail: {
        if (typeof history === "undefined")
            return []
        history.count
        return history.trail(24)
    }

    readonly property int minTemp: 10
    readonly property int maxTemp: 45
    readonly property int rhStep: 2
    readonly property int rows: maxTemp - minTemp + 1
    readonly property int columns: 100 / rhStep + 1
    readonly property int axisLeft: 34
    readonly property int axisTop: 18
    readonly property real cellWidth: (width - axisLeft) / columns
    readonly property real cellHeight: 9

    implicitHeight: axisTop + rows * cellHeight

    function cellTemp(row) { return minTemp + row }
    function cellHumidity(column) { return 100 - column * rhStep }
    function xFor(humidity) { return axisLeft + ((100 - humidity) / rhStep + 0.5) * cellWidth }
    function yFor(temp) { return axisTop + (temp - minTemp + 0.5) * cellHeight }

    // The cell whose drawn edges (rounded like in onPaint) contain the pixel
    // at `offset` from the area's start.
    function cellAt(offset, origin, size, count) {
        const pixel = origin + offset
        let cell = Math.floor(offset / size)
        if (cell > 0 && pixel < Math.round(origin + cell * size)) --cell
        else if (cell < count - 1 && pixel >= Math.round(origin + (cell + 1) * size)) ++cell
        return Math.max(0, Math.min(count - 1, cell))
    }

    function cssColor(color) {
        const c = Qt.color(color)
        return "rgba(" + Math.round(c.r * 255) + "," + Math.round(c.g * 255) + ","
               + Math.round(c.b * 255) + "," + c.a + ")"
    }

    Canvas {
        id: canvas
        anchors.fill: parent
        // Repaints only when the zones (stage, leaf offset), the theme or the
        // size change, not on every temperature or humidity step.
        property string key: [climate.stage, climate.leafOffsetNow, theme.accent, theme.foreground, root.width].join("|")
        onKeyChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const fills = [0, 1, 2, 3].map(z => root.cssColor(root.zoneColor(z)))
            for (let row = 0; row < root.rows; ++row) {
                for (let column = 0; column < root.columns; ++column) {
                    const zone = climate.zoneAt(root.cellTemp(row), root.cellHumidity(column))
                    // Whole-pixel edges, so neighbouring cells neither overlap nor leave gaps.
                    const x0 = Math.round(root.axisLeft + column * root.cellWidth)
                    const x1 = Math.round(root.axisLeft + (column + 1) * root.cellWidth)
                    const y0 = Math.round(root.axisTop + row * root.cellHeight)
                    const y1 = Math.round(root.axisTop + (row + 1) * root.cellHeight)
                    ctx.fillStyle = fills[zone]
                    ctx.fillRect(x0, y0, x1 - x0, y1 - y0)
                }
            }
        }
    }

    // The trail lies over the zones on its own, so new readings do not
    // redraw them. A dark line under a light one shows on every zone.
    Canvas {
        id: trailCanvas
        objectName: "vpdTrail"
        anchors.fill: parent
        property string key: [theme.foreground, theme.background, root.width].join("|")
        onKeyChanged: requestPaint()
        Connections {
            target: root
            function onTrailChanged() { trailCanvas.requestPaint() }
        }
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            ctx.save()
            ctx.beginPath()
            ctx.rect(root.axisLeft, root.axisTop, width - root.axisLeft, height - root.axisTop)
            ctx.clip()
            ctx.lineJoin = "round"
            for (const pass of [{color: theme.background, width: 4}, {color: theme.foreground, width: 1.5}]) {
                ctx.strokeStyle = pass.color
                ctx.lineWidth = pass.width
                for (let i = 1; i < root.trail.length; ++i) {
                    const a = root.trail[i - 1], b = root.trail[i]
                    if (b[3])   // a hole in the recording
                        continue
                    ctx.setLineDash(b[2] === 0 && pass.width < 4 ? [1.5, 2] : [])
                    ctx.beginPath()
                    ctx.moveTo(root.xFor(a[1]), root.yFor(a[0]))
                    ctx.lineTo(root.xFor(b[1]), root.yFor(b[0]))
                    ctx.stroke()
                }
            }
            ctx.restore()
        }
    }

    // Axis labels: humidity along the top, temperature down the left.
    Repeater {
        model: [100, 80, 60, 40, 20, 0]
        delegate: PlainLabel {
            required property int modelData
            x: root.xFor(modelData) - width / 2
            y: 0
            text: modelData + " %"
            color: theme.muted
            font.pixelSize: 10
        }
    }
    Repeater {
        model: [10, 15, 20, 25, 30, 35, 40, 45]
        delegate: PlainLabel {
            required property int modelData
            x: root.axisLeft - width - 6
            y: root.yFor(modelData) - height / 2
            text: modelData + "°"
            color: theme.muted
            font.pixelSize: 10
        }
    }

    // The current climate.
    Rectangle {
        readonly property bool inside: climate.airTemperature >= root.minTemp - 0.5 && climate.airTemperature <= root.maxTemp + 0.5
        visible: inside
        width: 14; height: 14
        radius: 7
        x: root.xFor(climate.humidity) - width / 2
        y: root.yFor(climate.airTemperature) - height / 2
        color: "transparent"
        border.width: 2
        border.color: theme.foreground
        Rectangle {
            anchors.centerIn: parent
            width: 4; height: 4; radius: 2
            color: theme.foreground
        }
    }

    // The place that is read, up to both scales.
    Rectangle {
        visible: area.reading
        x: Math.round(root.xFor(root.cellHumidity(area.column)))
        y: root.axisTop
        width: 1
        height: area.height
        color: theme.foreground
    }
    Rectangle {
        visible: area.reading
        x: root.axisLeft
        y: Math.round(root.yFor(root.cellTemp(area.row)))
        width: area.width
        height: 1
        color: theme.foreground
    }

    MouseArea {
        id: area
        x: root.axisLeft
        y: root.axisTop
        width: root.columns * root.cellWidth
        height: root.rows * root.cellHeight
        objectName: "vpdArea"
        hoverEnabled: !root.touch
        preventStealing: root.touch
        pressAndHoldInterval: 350
        cursorShape: root.pickable ? Qt.PointingHandCursor : Qt.ArrowCursor
        // Same whole-pixel edges as the drawn cells, so a click takes the cell it lands on.
        readonly property int column: root.cellAt(Math.floor(mouseX), root.axisLeft, root.cellWidth, root.columns)
        readonly property int row: root.cellAt(Math.floor(mouseY), root.axisTop, root.cellHeight, root.rows)
        // Reading leafOffsetNow makes the text follow a new leaf offset too.
        readonly property string values: (climate.leafOffsetNow, root.cellTemp(row) + " °C · " + root.cellHumidity(column) + " % · "
                                          + win.fmt(climate.leafVpdAt(root.cellTemp(row), root.cellHumidity(column)), 2) + " kPa")
        // A finger is on the chart, or was until a moment ago.
        property bool reading: false
        // It moved or rested: that only reads. A short tap takes the values.
        property bool onlyReads: false
        property point start
        property real viewTop: 0

        onPressed: mouse => {
            win.endTyping()
            onlyReads = root.touch && !root.pickable   // as it was when touched
            if (!root.touch)
                return
            start = Qt.point(mouse.x, mouse.y)
            viewTop = root.viewport ? root.mapFromItem(root.viewport, 0, 0).y : -Infinity
            letGo.stop()
            reading = true
        }
        onPositionChanged: mouse => {
            if (reading && Math.hypot(mouse.x - start.x, mouse.y - start.y) > Application.styleHints.startDragDistance)
                onlyReads = true
        }
        onPressAndHold: mouse => {
            onlyReads = root.touch
            mouse.accepted = false   // or a slow click would be none
        }
        onReleased: letGo.restart()
        onCanceled: letGo.restart()
        onClicked: {
            if (!root.pickable || onlyReads)
                return
            climate.airTemperature = root.cellTemp(row)
            climate.humidity = root.cellHumidity(column)
        }

        Timer {
            id: letGo
            interval: 3000
            onTriggered: area.reading = false
        }

        ToolTip.visible: hoverEnabled && containsMouse
        ToolTip.delay: 150
        ToolTip.text: values
    }

    // What the finger reads: above it, where it does not hide it. Where the
    // page ends above, beside it, or below on a chart too narrow for that.
    Rectangle {
        objectName: "vpdTip"
        readonly property real fingerX: area.x + Math.max(0, Math.min(area.width, area.mouseX))
        readonly property real fingerY: area.y + Math.max(0, Math.min(area.height, area.mouseY))
        readonly property bool fits: fingerY - 40 - height >= area.viewTop + 2
        visible: area.reading
        readonly property real beside: fingerX > root.width / 2 ? fingerX - 36 - width : fingerX + 36
        readonly property bool hasRoom: beside >= 0 && beside + width <= root.width
        x: fits || !hasRoom ? Math.max(0, Math.min(root.width - width, fingerX - width / 2)) : beside
        y: fits ? fingerY - 40 - height : hasRoom ? Math.max(area.viewTop + 2, fingerY - height / 2) : Math.max(area.viewTop + 2, fingerY + 40)
        width: tipText.implicitWidth + 16
        height: tipText.implicitHeight + 10
        radius: Math.min(6, theme.radius)
        color: theme.surface
        border.color: win.tint(theme.foreground, 0.3)
        PlainLabel {
            id: tipText
            anchors.centerIn: parent
            text: area.values
            font.weight: Font.Medium
        }
    }
}
