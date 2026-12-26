import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One or two curves of the plan that share a unit, drawn as steps: a value
// holds from its point's day until the next one. Points are dragged with the
// button held; a press on the line puts a new one there, a right click takes
// one away. With the keyboard: arrows move the chosen point, Page Up and Page
// Down choose another one, Delete takes it away.
ColumnLayout {
    id: root
    // Plan keys, the one for the lamps on first; the second is drawn dashed.
    property var keys: []
    property var names: []
    property string title
    property color color: theme.accent
    property real axisLow: 0
    property real axisHigh: 10
    property int viewFrom: 0
    property int viewTo: 100
    property real plotHeight: 96
    property bool showToday: false
    // The chosen point of the page: {key, section, index}, or null.
    property var selected: null
    signal picked(var point)
    // Text of a value with its unit, and more about a day (light only).
    property var valueText: (key, value) => String(value)
    property var moreText: (key, x) => ""

    readonly property bool mine: selected !== null && keys.indexOf(selected.key) >= 0
    readonly property bool edited: { plan.revision; return keys.some(k => !plan.isSuggestion(k)) }
    readonly property int axisLeft: 40
    readonly property int axisBottom: 18
    readonly property int axisTop: 8
    // [{key, points}] with the points in the shown time.
    readonly property var curves: {
        plan.revision
        return keys.map(k => ({key: k, points: plan.points(k).filter(p => p.x >= viewFrom && p.x < viewTo)}))
    }
    // The chosen point as Plan::points gives it, or null when it is not shown.
    readonly property var chosen: mine ? pointOf(selected) : null
    property var hovered: null
    // Whose day and value are shown: the point held, pointed at, or moved with
    // the keys. Not one that is merely chosen: the box would cover its neighbours.
    property bool byKeys: false
    readonly property var told: area.pressed || (byKeys && hovered === null) ? (mine ? selected : null) : hovered
    spacing: 0

    function xFor(day) { return axisLeft + (day - viewFrom) / Math.max(1, viewTo - viewFrom) * (plot.width - axisLeft - 6) }
    function yFor(v) { return axisTop + (1 - (v - axisLow) / (axisHigh - axisLow)) * (plot.height - axisBottom - axisTop) }
    function dayFor(x) { return Math.round(viewFrom + (x - axisLeft) / (plot.width - axisLeft - 6) * (viewTo - viewFrom)) }
    function valueFor(y) { return axisLow + (1 - (y - axisTop) / (plot.height - axisBottom - axisTop)) * (axisHigh - axisLow) }

    function pointOf(ref) {
        const curve = curves.find(c => c.key === ref.key)
        return curve ? curve.points.find(p => p.section === ref.section && p.index === ref.index) || null : null
    }
    // What is under the pointer: {key, section, index} of a point, {key, line:
    // true} of a line, or null.
    function hit(x, y, reach) {
        let best = null, least = reach
        for (const c of curves)
            for (const p of c.points) {
                const away = Math.hypot(xFor(p.x) - x, yFor(p.value) - y)
                if (away < least) {
                    least = away
                    best = {key: c.key, section: p.section, index: p.index}
                }
            }
        if (best !== null || x < axisLeft)
            return best
        least = reach * 0.7
        for (const c of curves) {
            // Also the upright part of a step belongs to the line.
            const day = viewFrom + (x - axisLeft) / (plot.width - axisLeft - 6) * (viewTo - viewFrom)
            const away = Math.abs(yFor(plan.valueAt(c.key, Math.floor(day))) - y)
            if (away < least) {
                least = away
                best = {key: c.key, line: true}
            }
        }
        return best
    }
    function removeChosen() {
        if (!mine || selected.index < 1)
            return
        const gone = selected
        picked(null)
        plan.removePoint(gone.key, gone.section, gone.index)
    }
    // Steps the chosen point by days and by steps of its value.
    function nudge(days, steps) {
        if (chosen === null)
            return
        byKeys = true
        const from = chosen
        plan.remember(selected.key)
        plan.movePoint(selected.key, selected.section, selected.index, from.x + days,
                       from.value + steps * plan.range(selected.key).step)
    }
    function choose(by) {
        byKeys = true
        const all = [].concat(...curves.map(c => c.points.map(p => ({key: c.key, section: p.section, index: p.index}))))
        if (all.length === 0)
            return
        const at = mine ? all.findIndex(p => p.key === selected.key && p.section === selected.section && p.index === selected.index) : -1
        picked(all[Math.max(0, Math.min(all.length - 1, at < 0 ? 0 : at + by))])
    }

    onCurvesChanged: canvas.requestPaint()
    onSelectedChanged: canvas.requestPaint()
    onHoveredChanged: canvas.requestPaint()
    onColorChanged: canvas.requestPaint()

    Connections {
        target: theme
        function onChanged() { canvas.requestPaint() }
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.preferredHeight: 26
        spacing: 10
        PlainLabel {
            Layout.fillWidth: true
            elide: Text.ElideRight
            text: root.title
            font.weight: Font.Medium
        }
        component Small: PlainLabel {
            id: small
            signal tapped()
            color: theme.muted
            font.pixelSize: 12
            font.underline: smallMouse.containsMouse
            Accessible.role: Accessible.Button
            Accessible.name: text
            Accessible.onPressAction: small.tapped()
            MouseArea {
                id: smallMouse
                anchors.fill: parent
                anchors.margins: -6
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: small.tapped()
            }
        }
        Small {
            objectName: "planRemove"
            visible: root.chosen !== null && root.selected.index > 0
            text: qsTr("Remove point")
            onTapped: root.removeChosen()
        }
        Small {
            objectName: "planReset"
            visible: root.edited
            text: qsTr("Back to the suggestion")
            onTapped: {
                root.picked(null)
                for (const key of root.keys)
                    plan.reset(key)
            }
        }
    }

    Item {
        id: plot
        objectName: "planPlot"
        Layout.fillWidth: true
        Layout.preferredHeight: root.plotHeight
        activeFocusOnTab: true
        onActiveFocusChanged: if (activeFocus && root.chosen === null) root.choose(0)
        onWidthChanged: canvas.requestPaint()
        onHeightChanged: canvas.requestPaint()
        Accessible.role: Accessible.Chart
        Accessible.name: root.title
        Accessible.description: root.chosen !== null ? tipDay.text + ", " + tipValue.text : ""
        Accessible.focusable: true
        Keys.onUpPressed: root.nudge(0, 1)
        Keys.onDownPressed: root.nudge(0, -1)
        Keys.onLeftPressed: root.nudge(-1, 0)
        Keys.onRightPressed: root.nudge(1, 0)
        Keys.onDeletePressed: root.removeChosen()
        Keys.onPressed: event => {
            if (event.key !== Qt.Key_PageUp && event.key !== Qt.Key_PageDown)
                return
            root.choose(event.key === Qt.Key_PageDown ? 1 : -1)
            event.accepted = true
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: -2
            visible: plot.activeFocus
            color: "transparent"
            radius: Math.min(6, theme.radius)
            border.color: win.tint(theme.foreground, 0.3)
        }

        Canvas {
            id: canvas
            anchors.fill: parent
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const bottom = height - root.axisBottom
                const upright = (day, color, dash, line) => {
                    ctx.strokeStyle = color
                    ctx.lineWidth = line
                    ctx.setLineDash(dash)
                    ctx.beginPath()
                    ctx.moveTo(root.xFor(day), root.axisTop)
                    ctx.lineTo(root.xFor(day), bottom)
                    ctx.stroke()
                    ctx.setLineDash([])
                }
                // The window for the change to 12 hours, as long as it is open.
                if (!plan.flipped) {
                    const from = Math.max(root.viewFrom, plan.windowAt)
                    const to = Math.min(root.viewTo, plan.windowAt + plan.flipDays)
                    if (to > from) {
                        ctx.fillStyle = win.tint(theme.foreground, 0.1)
                        ctx.fillRect(root.xFor(from), root.axisTop, root.xFor(to) - root.xFor(from), bottom - root.axisTop)
                    }
                }
                for (const week of root.weeks)
                    upright(week.x, win.tint(theme.foreground, 0.07), [], 1)
                ctx.strokeStyle = win.tint(theme.foreground, 0.14)
                for (let i = 0; i <= 2; ++i) {
                    const y = root.yFor(root.axisLow + i * (root.axisHigh - root.axisLow) / 2)
                    ctx.beginPath()
                    ctx.moveTo(root.axisLeft, y)
                    ctx.lineTo(width - 6, y)
                    ctx.stroke()
                }
                if (plan.bloomAt > root.viewFrom && plan.bloomAt < root.viewTo)
                    upright(plan.bloomAt, win.tint(theme.foreground, 0.5), plan.flipped ? [] : [4, 4], 1)
                if (plan.todayAt >= root.viewFrom && plan.todayAt < root.viewTo)
                    upright(plan.todayAt, theme.foreground, [1.5, 2.5], 1.5)

                root.curves.forEach((c, i) => {
                    const line = i === 0 ? root.color : win.tint(root.color, 0.75)
                    ctx.strokeStyle = line
                    ctx.lineWidth = 2
                    ctx.setLineDash(i === 0 ? [] : [6, 4])
                    ctx.beginPath()
                    let y = root.yFor(plan.valueAt(c.key, root.viewFrom))
                    ctx.moveTo(root.xFor(root.viewFrom), y)
                    for (const p of c.points) {
                        ctx.lineTo(root.xFor(p.x), y)
                        y = root.yFor(p.value)
                        ctx.lineTo(root.xFor(p.x), y)
                    }
                    ctx.lineTo(root.xFor(root.viewTo), y)
                    ctx.stroke()
                    ctx.setLineDash([])
                })
                for (const c of root.curves)
                    for (const p of c.points) {
                        const is = ref => ref !== null && ref.key === c.key && ref.section === p.section && ref.index === p.index
                        const x = root.xFor(p.x), y = root.yFor(p.value)
                        ctx.fillStyle = root.color
                        ctx.strokeStyle = theme.surface
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        ctx.arc(x, y, is(root.hovered) || is(root.selected) ? 6.5 : 5, 0, 2 * Math.PI)
                        ctx.fill()
                        ctx.stroke()
                        if (is(root.selected)) {
                            ctx.strokeStyle = theme.foreground
                            ctx.lineWidth = 1.5
                            ctx.beginPath()
                            ctx.arc(x, y, 8.5, 0, 2 * Math.PI)
                            ctx.stroke()
                        }
                    }
            }
        }

        Repeater {
            model: 3
            delegate: PlainLabel {
                required property int index
                readonly property real value: root.axisHigh - index * (root.axisHigh - root.axisLow) / 2
                width: root.axisLeft - 8
                horizontalAlignment: Text.AlignRight
                y: root.yFor(value) - height / 2
                font.pixelSize: 11
                color: theme.muted
                text: win.fmt(value, value % 1 === 0 ? 0 : 1)
            }
        }
        // Weeks, as many as fit: W for growth, F for flowering.
        Repeater {
            model: root.weeks.filter(w => w.told)
            delegate: PlainLabel {
                required property var modelData
                x: root.xFor(modelData.x) + 2
                y: plot.height - root.axisBottom + 2
                font.pixelSize: 11
                color: modelData.bloom ? theme.foreground : theme.muted
                text: (modelData.bloom ? qsTr("F%1") : qsTr("W%1")).arg(modelData.week)
            }
        }
        PlainLabel {
            visible: root.showToday && plan.todayAt >= root.viewFrom && plan.todayAt < root.viewTo && tip.visible === false
            x: Math.min(plot.width - width, root.xFor(plan.todayAt) + 4)
            y: 0
            font.pixelSize: 11
            color: theme.foreground
            text: qsTr("today")
        }

        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            property var over: null      // what the pointer is on
            property var grabbed: null   // what is held: a point, or a line that gets one
            property bool moved: false
            property point from
            property point offset
            cursorShape: pressed && grabbed !== null ? Qt.ClosedHandCursor
                       : over === null ? Qt.ArrowCursor : over.line ? Qt.CrossCursor : Qt.OpenHandCursor

            function addAt(x) {
                const day = Math.max(root.viewFrom, Math.min(root.viewTo - 1, root.dayFor(x)))
                const at = plan.addPoint(grabbed.key, day, plan.valueAt(grabbed.key, day))
                grabbed = {key: grabbed.key, section: at.section, index: at.index}
                root.picked(grabbed)
            }
            onPressed: mouse => {
                win.endTyping()
                plot.forceActiveFocus()
                root.byKeys = false
                moved = false
                from = Qt.point(mouse.x, mouse.y)
                grabbed = root.hit(mouse.x, mouse.y, 16)
                if (grabbed === null) {
                    // Nothing here: the page may scroll.
                    root.picked(null)
                    mouse.accepted = false
                    return
                }
                if (grabbed.line)
                    return
                root.picked(grabbed)
                const p = root.pointOf(grabbed)
                offset = Qt.point(root.xFor(p.x) - mouse.x, root.yFor(p.value) - mouse.y)
            }
            onPositionChanged: mouse => {
                if (!pressed || grabbed === null) {
                    over = root.hit(mouse.x, mouse.y, 16)
                    root.hovered = over !== null && !over.line ? over : null
                    return
                }
                if (!(pressedButtons & Qt.LeftButton))
                    return
                if (!moved) {
                    // A click with a shaky hand moves nothing.
                    if (Math.hypot(mouse.x - from.x, mouse.y - from.y) < 4)
                        return
                    moved = true
                    if (grabbed.line) {
                        addAt(from.x)
                        offset = Qt.point(0, 0)
                    } else {
                        plan.remember(grabbed.key)
                    }
                }
                plan.movePoint(grabbed.key, grabbed.section, grabbed.index,
                               root.dayFor(mouse.x + offset.x), root.valueFor(mouse.y + offset.y))
            }
            onReleased: mouse => {
                if (grabbed !== null && !moved) {
                    if (mouse.button === Qt.RightButton && !grabbed.line)
                        root.removeChosen()
                    else if (mouse.button === Qt.LeftButton && grabbed.line)
                        addAt(from.x)
                }
                grabbed = null
                root.hovered = null
            }
            onCanceled: grabbed = null
            onExited: { over = null; root.hovered = null }
        }

        // The day and the value of the point held, chosen or pointed at.
        Rectangle {
            id: tip
            readonly property var point: root.told !== null ? root.pointOf(root.told) : null
            readonly property real pointX: point !== null ? root.xFor(point.x) : 0
            visible: point !== null
            x: pointX + 14 + width > plot.width ? pointX - 14 - width : pointX + 14
            y: point !== null ? Math.max(0, Math.min(plot.height - root.axisBottom - height, root.yFor(point.value) - height / 2)) : 0
            width: tipColumn.implicitWidth + 14
            height: tipColumn.implicitHeight + 8
            radius: Math.min(6, theme.radius)
            color: theme.surface
            border.color: win.tint(theme.foreground, 0.25)
            Column {
                id: tipColumn
                x: 7
                y: 4
                spacing: 1
                PlainLabel {
                    id: tipDay
                    font.pixelSize: 11
                    color: theme.muted
                    readonly property var info: { plan.revision; return tip.point !== null ? plan.dayInfo(tip.point.x) : null }
                    text: info === null ? "" : (info.bloom ? qsTr("Flowering day %1, %2") : qsTr("Growth day %1, %2")).arg(info.day)
                                               .arg(Number(info.date.slice(8)) + "." + Number(info.date.slice(5, 7)) + ".")
                }
                PlainLabel {
                    id: tipValue
                    objectName: "planTip"
                    font.pixelSize: 12
                    font.weight: Font.Medium
                    text: tip.point === null ? "" : (root.keys.length > 1 ? root.names[root.keys.indexOf(root.told.key)] + ": " : "")
                                                     + root.valueText(root.told.key, tip.point.value)
                }
                PlainLabel {
                    visible: text !== ""
                    font.pixelSize: 11
                    color: theme.muted
                    text: { plan.revision; return tip.point === null ? "" : root.moreText(root.told.key, tip.point.x) }
                }
            }
        }
    }

    // Every week's first day in the shown time: {x, week, bloom, told}.
    readonly property var weeks: {
        plan.revision
        const out = [], bloom = plan.bloomAt
        const perWeek = 7 * (plot.width - axisLeft - 6) / Math.max(1, viewTo - viewFrom)
        const every = Math.max(1, Math.ceil(26 / Math.max(1, perWeek)))
        for (const section of [{from: 0, to: bloom, bloom: false}, {from: bloom, to: viewTo, bloom: true}])
            for (let week = 1, x = section.from; x < section.to; ++week, x += 7)
                if (x >= viewFrom && x < viewTo)
                    // The last weeks of growth make room for the first one of flowering.
                    out.push({x: x, week: week, bloom: section.bloom, told: (week - 1) % every === 0
                              && xFor(x) + 24 < plot.width && (section.bloom || viewTo <= bloom || xFor(bloom) - xFor(x) > 26)})
        return out
    }
    onWeeksChanged: canvas.requestPaint()
}
