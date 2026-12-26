import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The grow as curves on real dates: a day, a week, a month, the whole grow or
// a year at a time. On top the stage, below it the work on the plants, the
// changes of the plan, the window for 12 hours and the harvest as bars, then a
// curve each for temperature, humidity, VPD and light: what was measured up to
// now, and dashed what the plan says, for the days to come that alone. The
// name of a curve makes it large. A click on a day opens a card beside it. The
// work can be dragged to another day; light and fan are changed on the plan's
// own curves only, as they set the controller.
//
// Days are axis days of the plan (0: the first day of the grow), which may
// also lie before it; a time of day is a fraction of one. Keys: Left and Right
// choose a day, Page Up and Page Down turn the page, Home goes to today, Enter
// opens the day, Escape closes the card, Shift with an arrow moves the work.
ColumnLayout {
    id: root
    // The colours of the plan's curves, see PlanPage.
    property var colors: []
    // A line of text: one of the plan's changes.
    property var changeText: change => ""

    enum View { Day, Week, Month, Grow, Year }
    property int view: PlanTimeline.Week
    // A day of the time shown and the day chosen, as dates, as the first day
    // of the grow may change (empty: today, none); where on it was clicked,
    // and the work that was clicked.
    property string shown: ""
    property string picked: ""
    property real pickedTime: 0.5
    property string pickedCare: ""
    // How many minutes after the lamps the fan changes its rule.
    property int fanAfterOn: 0
    property int fanAfterOff: 0
    // The curve shown large, or empty for all of them.
    property string large: ""

    readonly property real dayMs: 86400000
    readonly property real firstMs: { plan.revision; return msOf(plan.dayInfo(0).date) }
    readonly property int today: plan.todayAt
    readonly property int at: shown === "" ? today : axisOf(msOf(shown))
    // Today is growth until the button for flowering is pressed, see stageOf.
    readonly property int bloomFrom: { plan.revision; return plan.bloomAt + (!plan.flipped && plan.bloomAt === today ? 1 : 0) }
    readonly property int chosen: picked === "" ? today : axisOf(msOf(picked))
    // Now, as a day with its fraction.
    property real now: nowAt()
    readonly property int growDays: { plan.revision; return Math.max(plan.days, today + 1) }

    // The days shown: from the first to before the last.
    readonly property var span: {
        translator.language
        const d = dateOf(at), y = d.getUTCFullYear(), m = d.getUTCMonth()
        switch (view) {
        case PlanTimeline.Day: return [at, at + 1]
        case PlanTimeline.Week: {
            const start = at - (d.getUTCDay() - Qt.locale().firstDayOfWeek + 7) % 7
            return [start, start + 7]
        }
        case PlanTimeline.Month: return [axisOf(Date.UTC(y, m, 1)), axisOf(Date.UTC(y, m + 1, 1))]
        case PlanTimeline.Grow: return [0, growDays]
        }
        return [axisOf(Date.UTC(y, 0, 1)), axisOf(Date.UTC(y + 1, 0, 1))]
    }
    readonly property int from: span[0]
    readonly property int to: span[1]
    // Single readings for a day or a week, else one value a day.
    readonly property bool fine: to - from <= 7

    readonly property int axisLeft: 40
    readonly property real perDay: (chart.width - axisLeft - 4) / (to - from)

    readonly property var measured: {
        history.count
        return history.calendar(isoOf(from), isoOf(to - 1))
    }
    readonly property var cares: { plan.revision; return plan.care() }
    // [{key, name, unit, color, step (of the scale), least (it covers), decimals}]
    readonly property var metrics: [
        {key: "temperature", name: qsTr("Temperature (°C)"), unit: "°C", color: colors[2], step: 2, least: 8, decimals: 1},
        {key: "humidity", name: qsTr("Humidity (%)"), unit: "%", color: colors[3], step: 10, least: 30, decimals: 0},
        {key: "vpd", name: qsTr("VPD (kPa)"), unit: "kPa", color: colors[4], step: 0.2, least: 0.8, decimals: 2},
        {key: "light", name: qsTr("Light (level)"), unit: "", color: colors[1], step: 10, least: 10, decimals: 0}
    ]
    // The readings by metric: [[axis day, value, after a hole], ...].
    readonly property var readings: {
        history.count
        const out = {}
        for (const m of metrics)
            out[m.key] = fine ? history.readings(m.key, isoOf(from), isoOf(to - 1)).map(p => [p[0] + from, p[1], p[2]]) : []
        return out
    }
    // When the lamps are off, for the shade behind a day or a week: as
    // measured, and by the plan for the time to come.
    readonly property var nights: {
        plan.revision
        if (!fine)
            return []
        const out = []
        let off = NaN, last = NaN
        for (const p of readings.light) {
            if (!isNaN(off) && (p[2] || p[1] > 0)) {
                out.push([off, p[2] ? last : p[0]])
                off = NaN
            }
            if (isNaN(off) && p[1] === 0)
                off = p[0]
            last = p[0]
        }
        if (!isNaN(off))
            out.push([off, last])
        const start = Math.max(from, isNaN(last) || now - last > 1 / 24 ? now : last)
        for (let day = Math.max(from, today); day < Math.min(to, growDays); ++day)
            for (const part of lampParts(day))
                if (!part.on && part.to > start)
                    out.push([Math.max(start, part.from), part.to])
        return out
    }

    // What is drawn over the days: [{kind, key, from, to, solid (last day of
    // the full part), text, color, done}], first and last day included.
    readonly property var bars: {
        plan.revision
        const out = []
        for (const c of cares)
            out.push({kind: "care", key: c.key, from: c.x - c.span, to: c.x + c.span, solid: c.x + c.span,
                      text: c.span > 0 ? qsTr("Defoliate") : qsTr("Top-dress"), color: colors[2], done: c.done !== ""})
        if (!plan.flipped)
            out.push({kind: "window", key: "", from: plan.windowAt, to: plan.windowAt + plan.flipDays - 1, solid: plan.windowAt - 1,
                      text: qsTr("Window for 12/12"), color: String(theme.foreground), done: false})
        else
            out.push({kind: "change", key: "", from: plan.bloomAt, to: plan.bloomAt, solid: plan.bloomAt, text: "12/12", color: colors[0], done: false})
        // Over a longer time the steps of the plan's lines say enough.
        if (to - from <= 31) {
            const days = {}
            for (const c of plan.changes(from, to - 1))
                (days[c.x] = days[c.x] || []).push(c)
            for (const day of Object.keys(days).map(Number).sort((a, b) => a - b))
                if (day !== plan.bloomAt)
                    out.push({kind: "change", key: String(day), from: day, to: day, solid: day, color: colors[0], done: false,
                              text: days[day].map(shortChange).join(", ")})
        }
        climate.strains.forEach((s, i) => {
            const most = Math.max(s.minDays, s.maxDays)
            const least = Math.min(s.minDays, s.maxDays) || most
            if (most > 0)
                out.push({kind: "harvest", key: String(i), from: plan.bloomAt + least, to: plan.bloomAt + most + climate.lateDays,
                          solid: plan.bloomAt + most, text: win.strainName(i), color: colors[5], done: false})
        })
        return out
    }
    // Those in the time shown, each in the first line where bar and name are free.
    readonly property var laid: {
        const lanes = [], out = [], right = chart.width - 4
        for (const bar of bars.filter(b => b.to >= from && b.from < to).sort((a, b) => a.from - b.from)) {
            const x = Math.max(axisLeft, xFor(bar.from)), width = Math.max(5, Math.min(right, xFor(bar.to + 1)) - x)
            const text = (bar.done ? "✓ " : "") + bar.text, name = Math.ceil(metricsOfText.advanceWidth(text)) + 10
            // Inside the bar, else behind it, else in front.
            const inside = name <= width, behind = x + width + name <= right
            const nameX = inside ? x : behind ? x + width : Math.max(axisLeft, x - name)
            const begin = Math.min(x, nameX), end = Math.max(x + width, nameX + name)
            let lane = lanes.findIndex(taken => taken.every(t => t[1] <= begin || t[0] >= end))
            if (lane < 0)
                lane = lanes.push([]) - 1
            lanes[lane].push([begin, end + 4])
            out.push({bar: bar, x: x, width: width, nameX: nameX, nameWidth: name, text: text, lane: lane})
        }
        return {bars: out, count: lanes.length}
    }

    // The photos of the plants by date, and those that have room on the
    // chart: at their time on a day, else the last one of each day, the
    // newest first where they are too close. [{photo, x, count (of the day)}]
    readonly property bool hasPhotos: typeof photos !== "undefined"
    readonly property var photosByDate: {
        const out = {}
        if (hasPhotos) {
            photos.revision
            for (const p of photos.plants())
                (out[p.date] = out[p.date] || []).push(p)
        }
        return out
    }
    readonly property int photoSize: 40
    readonly property var laidPhotos: {
        const out = [], half = photoSize / 2, right = chart.width - 4
        let free = Infinity
        const put = (photo, centre, count) => {
            const x = Math.max(axisLeft, Math.min(right - photoSize, centre - half))
            if (x + photoSize > free)
                return
            free = x - 3
            out.push({photo: photo, x: x, count: count})
        }
        for (const date of Object.keys(photosByDate).sort().reverse()) {
            const day = axisOf(msOf(date)), list = photosByDate[date]
            if (day < from || day >= to)
                continue
            if (view === PlanTimeline.Day)
                list.slice().reverse().forEach(p => put(p, xFor(day + placeOf(p.time)), 1))
            else
                put(list[list.length - 1], xFor(day + 0.5), list.length)
        }
        return out
    }

    spacing: 8

    // Where in its day a moment lies. By the way the readings go, so a clock
    // time is another place on the two days a year that the clocks change.
    function placeOf(ms) { const d = new Date(ms); return history.placeOfClock(Qt.formatDate(d, "yyyy-MM-dd"), d.getHours() * 60 + d.getMinutes()) }
    function msOf(iso) { return Date.UTC(iso.slice(0, 4), iso.slice(5, 7) - 1, iso.slice(8)) }
    function axisOf(ms) { return Math.round((ms - firstMs) / dayMs) }
    function dateOf(x) { return new Date(firstMs + Math.floor(x) * dayMs) }
    function isoOf(x) { return dateOf(x).toISOString().slice(0, 10) }
    function nowAt() { return today + placeOf(Date.now()) }
    function xFor(day) { return axisLeft + (day - from) * perDay }
    function dayFor(x) { return Math.max(from, Math.min(to - 0.0001, from + (x - axisLeft) / perDay)) }

    function choose(day, time) {
        picked = isoOf(day)
        pickedTime = time === undefined ? 0.5 : time
        pickedCare = ""
        if (day < from || day >= to)
            shown = isoOf(day)
    }
    function close() { picked = ""; pickedCare = "" }
    function show(which) {
        // Stays with the chosen day, else with today when that is in sight.
        if (picked !== "")
            shown = picked
        else if (today >= from && today < to)
            shown = ""
        view = which
    }
    function openDay() { shown = picked; close(); view = PlanTimeline.Day }
    function turn(by) {
        if (view === PlanTimeline.Grow)
            return
        close()
        shown = isoOf(by < 0 ? from - 1 : to)
    }
    function goToday() { close(); shown = ""; now = nowAt() }

    // In growth or flowering, or in neither: 0, 1, -1. Today flowers only
    // once the button for it was pressed.
    function stageOf(x) {
        return x < 0 || x >= plan.days ? -1 : x >= plan.bloomAt && (plan.flipped || x !== today) ? 1 : 0
    }
    // Flowering is also the stronger one: some themes are all grey.
    function stageColor(stage) { return stage === 1 ? win.tint(colors[5], 0.4) : win.tint(colors[2], 0.14) }
    function planned(key, x) { return x === today ? plan.valueToday(key) : plan.valueAt(key, x) }
    // [{from, to, on}] of an axis day by the plan's lamp hours; for the fan's
    // rules, which change later than the lamps as long as something is left of
    // both (as Drive::groups does it).
    function lampParts(day, fan) {
        let start = plan.setting(stageOf(day) === 1 ? "lampsOnBloom" : "lampsOnGrowth") / 1440, hours = planned("hours", day) / 24
        if (hours >= 1 || hours <= 0)
            return [{from: day, to: day + 1, on: hours > 0}]
        const later = hours + (fanAfterOff - fanAfterOn) / 1440
        if (fan && later > 0 && later < 1) {
            start = (start + fanAfterOn / 1440) % 1
            hours = later
        }
        const end = start + hours
        return (end <= 1 ? [[0, start, false], [start, end, true], [end, 1, false]]
                         : [[0, end - 1, true], [end - 1, start, false], [start, 1, true]])
            .filter(p => p[1] > p[0])
            .map(p => ({from: day + history.placeOfClock(isoOf(day), p[0] * 1440), to: day + history.placeOfClock(isoOf(day), p[1] * 1440), on: p[2]}))
    }
    // The plan's lines for a metric over the days shown: [{on, parts: [[from,
    // to, value], ...]}]. On a day or a week a limit stands only where the
    // lamps are as it says.
    function planLines(metric) {
        plan.revision
        const out = []
        const keys = metric === "light" ? ["level"] : plan.shownKeys().filter(k => k.startsWith(metric))
        for (const key of keys) {
            const on = !key.endsWith("Off"), parts = []
            for (let day = Math.max(0, from); day < Math.min(to, plan.days); ++day) {
                const value = planned(key, day)
                if (!fine) {
                    parts.push([day, day + 1, value])
                    continue
                }
                for (const p of lampParts(day, metric !== "light")) {
                    if (p.on === on)
                        parts.push([p.from, p.to, value])
                    else if (metric === "light")
                        parts.push([p.from, p.to, 0])
                }
            }
            out.push({on: on, parts: parts})
        }
        return out
    }
    // Days whose single readings are gone, or a longer time: [low, mean, high].
    function daySpan(metric, day) {
        const entry = measured[isoOf(day)]
        if (entry === undefined)
            return null
        if (metric === "light")
            return entry.level === undefined ? (entry.lit === 0 ? [0, 0, 0] : null) : [entry.level, entry.level, entry.level]
        const v = entry.all[metric]
        return v === undefined ? null : v
    }
    // The reading next to a time, or null in a hole.
    function readingAt(metric, time) {
        const points = readings[metric]
        let best = null
        if (metric === "light") {
            for (let i = 0; i < points.length && points[i][0] <= time; ++i)
                best = i + 1 < points.length ? (points[i + 1][2] && time - points[i][0] > 1 / 48 ? null : points[i])
                     : time - points[i][0] <= 1 / 48 ? points[i] : null
            return best === null ? null : best[1]
        }
        for (const p of points)
            if (best === null || Math.abs(p[0] - time) < Math.abs(best[0] - time))
                best = p
        return best !== null && Math.abs(best[0] - time) <= 1 / 48 ? best[1] : null
    }
    function number(metric, v) { return win.fmt(v, metric.decimals) }
    function timeText(time) {
        const minutes = history.clockAt(isoOf(time), time - Math.floor(time))
        return Math.floor(minutes / 60) + ":" + String(minutes % 60).padStart(2, "0")
    }
    function shortChange(c) {
        const n = win.fmt(c.to, c.to % 1 === 0 ? 0 : plan.range(c.key).decimals)
        return c.key === "level" ? qsTr("Level %1").arg(n) : c.key === "hours" ? qsTr("%1 h").arg(n)
             : c.key.startsWith("temperature") ? "> " + n + "°" : c.key.startsWith("humidity") ? "> " + n + " %" : "< " + n
    }
    function monthName(x, format) { return Qt.locale().standaloneMonthName(dateOf(x).getUTCMonth(), format) }
    function dayAndMonth(x) { const d = dateOf(x); return d.getUTCDate() + "." + (d.getUTCMonth() + 1) + "." }

    Timer { interval: 60000; repeat: true; running: root.visible; onTriggered: root.now = root.nowAt() }
    onTodayChanged: now = nowAt()

    // Not a visual item, so it does not take the window's font by itself.
    FontMetrics { id: metricsOfText; font.family: win.font.family; font.pixelSize: 11 }

    StageChips {
        objectName: "timelineView"
        Layout.fillWidth: true
        names: [qsTr("Day"), qsTr("Week"), qsTr("Month"), qsTr("Grow"), qsTr("Year")]
        current: root.view
        onPicked: index => root.show(index)
    }

    // The time shown and the way to the others
    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        PlainLabel {
            objectName: "timelineTitle"
            Layout.fillWidth: true
            elide: Text.ElideRight
            font.pixelSize: 16
            font.weight: Font.Medium
            text: {
                translator.language
                const year = root.dateOf(root.from).getUTCFullYear()
                switch (root.view) {
                case PlanTimeline.Day: return Qt.locale().standaloneDayName(root.dateOf(root.from).getUTCDay(), Locale.LongFormat) + ", " + win.dayText(root.isoOf(root.from))
                case PlanTimeline.Month: return root.monthName(root.from, Locale.LongFormat) + " " + year
                case PlanTimeline.Year: return year
                }
                return qsTr("%1 to %2").arg(root.dayAndMonth(root.from)).arg(win.dayText(root.isoOf(root.to - 1)))
            }
        }
        component Turn: ToolButton {
            property string name
            Layout.preferredWidth: 40
            focusPolicy: Qt.TabFocus
            font.pixelSize: 20
            Accessible.name: name
            visible: root.view !== PlanTimeline.Grow
        }
        Button {
            objectName: "timelineToday"
            flat: true
            focusPolicy: Qt.TabFocus
            enabled: root.today < root.from || root.today >= root.to
            text: qsTr("Today")
            onClicked: root.goToday()
        }
        Turn { objectName: "timelineBack"; text: "‹"; name: qsTr("Earlier"); onClicked: root.turn(-1) }
        Turn { objectName: "timelineOn"; text: "›"; name: qsTr("Later"); onClicked: root.turn(1) }
    }

    Item {
        id: chart
        objectName: "timelineChart"
        Layout.fillWidth: true
        // Room for the card where it is the taller one.
        implicitHeight: Math.max(axis.y + axis.height, card.visible ? card.y + card.implicitHeight + 4 : 0)
        activeFocusOnTab: true
        Accessible.role: Accessible.Chart
        Accessible.name: card.visible ? cardTitle.text : qsTr("Timeline of the grow")
        Accessible.focusable: true

        readonly property int barHeight: 20
        readonly property int barsTop: 24
        readonly property int photosTop: barsTop + root.laid.count * barHeight + 3
        readonly property int curvesTop: photosTop + (root.laidPhotos.length > 0 ? root.photoSize + 6 : 0) + 3
        readonly property int laneHeight: root.large !== "" ? 300 : 92

        function moveWork(by) {
            const near = root.cares.filter(c => Math.abs(c.x - root.chosen) <= c.span)
            const care = near.find(c => c.key === root.pickedCare) || near[0]
            if (root.picked === "" || !care)
                return
            plan.remember(care.key)
            plan.moveCare(care.key, care.x + by)
            root.choose(root.cares.find(c => c.key === care.key).x)
            root.pickedCare = care.key
        }
        function step(event, by) {
            if (event.modifiers & Qt.ShiftModifier)
                moveWork(by)
            else if (root.picked === "")
                root.choose(root.today >= root.from && root.today < root.to ? root.today : by > 0 ? root.from : root.to - 1)
            else
                root.choose(root.view === PlanTimeline.Grow ? Math.max(root.from, Math.min(root.to - 1, root.chosen + by)) : root.chosen + by)
        }
        Keys.onLeftPressed: event => step(event, -1)
        Keys.onRightPressed: event => step(event, 1)
        Keys.onReturnPressed: event => { if (root.picked !== "") root.openDay(); else event.accepted = false }
        Keys.onPressed: event => {
            if (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown)
                root.turn(event.key === Qt.Key_PageUp ? -1 : 1)
            else if (event.key === Qt.Key_Home)
                root.goToday()
            else
                return
            event.accepted = true
        }

        Rectangle {
            visible: chart.activeFocus
            anchors.fill: parent
            anchors.margins: -4
            color: "transparent"
            border.width: 2
            border.color: win.tint(theme.foreground, 0.5)
            radius: Math.min(6, theme.radius)
        }

        // The stage, with its weeks where there is room
        Repeater {
            model: [0, 1]
            delegate: Rectangle {
                id: stage
                required property int modelData
                readonly property int begin: { plan.revision; return Math.max(root.from, modelData === 0 ? 0 : root.bloomFrom) }
                readonly property int end: { plan.revision; return Math.min(root.to, modelData === 0 ? Math.min(root.bloomFrom, plan.days) : plan.days) }
                readonly property int origin: { plan.revision; return modelData === 0 ? 0 : plan.bloomAt }
                objectName: "timelineStage:" + modelData
                visible: end > begin
                x: root.xFor(begin)
                width: Math.max(0, end - begin) * root.perDay
                height: 20
                color: root.stageColor(modelData)
                PlainLabel {
                    id: stageName
                    x: 6
                    width: Math.min(implicitWidth, parent.width - 8)
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    font.pixelSize: 12
                    text: {
                        const name = stage.modelData === 0 ? qsTr("Growth") : qsTr("Flowering"), day = stage.begin - stage.origin
                        return root.view === PlanTimeline.Day ? (stage.modelData === 0 ? qsTr("Growth, day %1 (week %2)") : qsTr("Flowering, day %1 (week %2)"))
                                                                    .arg(day + 1).arg(Math.floor(day / 7) + 1) : name
                    }
                }
                Repeater {
                    // The weeks that begin in sight.
                    model: {
                        const out = []
                        if (root.view === PlanTimeline.Day || 7 * root.perDay < 30)
                            return out
                        for (let day = stage.begin; day < stage.end; ++day)
                            if ((day - stage.origin) % 7 === 0)
                                out.push(day)
                        return out
                    }
                    delegate: Item {
                        required property int modelData
                        x: (modelData - stage.begin) * root.perDay
                        height: 20
                        Rectangle { width: 1; height: parent.height; color: win.tint(theme.foreground, 0.25); visible: parent.x > 0 }
                        PlainLabel {
                            visible: parent.x > stageName.width + 10 && parent.x + implicitWidth + 6 < stage.width
                            x: 4
                            height: 20
                            verticalAlignment: Text.AlignVCenter
                            font.pixelSize: 11
                            text: (stage.modelData === 1 ? qsTr("FW%1") : qsTr("W%1")).arg((parent.modelData - stage.origin) / 7 + 1)
                        }
                    }
                }
            }
        }

        Repeater {
            model: root.laid.bars
            delegate: Item {
                id: bar
                required property var modelData
                readonly property var entry: modelData.bar
                objectName: "timelineBar:" + entry.kind + ":" + entry.key
                x: modelData.x
                y: chart.barsTop + modelData.lane * chart.barHeight
                width: modelData.width
                height: chart.barHeight - 3
                // The part that is certain, and the open one after it.
                Rectangle {
                    anchors.fill: parent
                    radius: Math.min(3, theme.radius)
                    color: win.tint(bar.entry.color, 0.12)
                    border.width: 1
                    border.color: win.tint(bar.entry.color, 0.5)
                }
                Rectangle {
                    visible: width > 0
                    width: Math.max(0, Math.min(parent.width, root.xFor(bar.entry.solid + 1) - bar.x))
                    height: parent.height
                    radius: Math.min(3, theme.radius)
                    color: win.tint(bar.entry.color, bar.entry.done ? 0.15 : 0.45)
                }
                PlainLabel {
                    x: bar.modelData.nameX - bar.x + 5
                    width: bar.modelData.nameWidth
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: 11
                    color: bar.entry.done ? theme.muted : theme.foreground
                    text: bar.modelData.text
                }
            }
        }

        // The photos, below the bars; a click shows one large
        component Thumb: Rectangle {
            id: thumb
            property var photo
            property int count: 1
            function open() { win.showPhotos(0, photo.id) }
            color: win.tint(theme.foreground, 0.08)
            border.width: activeFocus ? 2 : 0
            border.color: theme.foreground
            activeFocusOnTab: true
            Keys.onSpacePressed: open()
            Keys.onReturnPressed: open()
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Photos of %1: %2").arg(win.dayText(photo.date)).arg(count)
            Accessible.focusable: true
            Accessible.onPressAction: open()
            Image {
                anchors.fill: parent
                anchors.margins: thumb.border.width
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
                sourceSize.width: 160
                source: thumb.photo.thumb
            }
            Rectangle {
                visible: thumb.count > 1
                anchors.right: parent.right; anchors.bottom: parent.bottom
                width: number.implicitWidth + 6; height: 14
                color: theme.surface
                PlainLabel { id: number; anchors.centerIn: parent; font.pixelSize: 10; text: thumb.count }
            }
            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: thumb.open() }
        }
        Repeater {
            model: root.laidPhotos
            delegate: Thumb {
                required property var modelData
                objectName: "timelinePhoto:" + photo.date
                photo: modelData.photo
                count: modelData.count
                x: modelData.x
                y: chart.photosTop
                width: root.photoSize; height: root.photoSize
            }
        }

        // A curve for each metric
        Repeater {
            id: lanes
            model: root.metrics.filter(m => root.large === "" || root.large === m.key)
            delegate: Item {
                id: lane
                required property int index
                required property var modelData
                readonly property var lines: root.planLines(modelData.key)
                readonly property var points: root.readings[modelData.key]
                // By day: for a longer time, and for days whose readings are gone.
                // Not today: the mean of half a day says nothing next to whole ones.
                readonly property var days: {
                    const have = {}, out = []
                    for (const p of points)
                        have[Math.floor(p[0])] = true
                    for (let day = root.from; day < Math.min(root.to, root.today); ++day) {
                        const v = have[day] ? null : root.daySpan(modelData.key, day)
                        if (v !== null)
                            out.push([day, v[0], v[1], v[2]])
                    }
                    return out
                }
                // Lowest and highest value of the scale.
                readonly property var extent: {
                    if (modelData.key === "light")
                        return [0, 10]
                    let low = Infinity, high = -Infinity
                    const add = v => { low = Math.min(low, v); high = Math.max(high, v) }
                    points.forEach(p => add(p[1]))
                    days.forEach(d => { add(d[1]); add(d[3]) })
                    lines.forEach(l => l.parts.forEach(p => add(p[2])))
                    if (!isFinite(low))
                        return [0, modelData.least]
                    const step = modelData.step
                    low = Math.floor(low / step + 0.001) * step
                    high = Math.ceil(high / step - 0.001) * step
                    while (high - low < modelData.least - 0.001) {
                        high += step
                        if (high - low < modelData.least - 0.001 && low >= step)
                            low -= step
                    }
                    return [low, high]
                }
                readonly property int plotTop: 22
                readonly property real plotHeight: height - plotTop - 6
                function yFor(v) { return plotTop + 3 + (1 - (v - extent[0]) / (extent[1] - extent[0])) * (plotHeight - 6) }
                objectName: "timelineLane:" + modelData.key
                y: chart.curvesTop + index * chart.laneHeight
                width: chart.width
                height: chart.laneHeight
                onLinesChanged: canvas.requestPaint()
                onPointsChanged: canvas.requestPaint()
                onDaysChanged: canvas.requestPaint()
                onExtentChanged: canvas.requestPaint()

                Canvas {
                    id: canvas
                    anchors.fill: parent
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    Connections {
                        target: root
                        function onNightsChanged() { canvas.requestPaint() }
                        function onSpanChanged() { canvas.requestPaint() }
                    }
                    Connections { target: axis; function onTicksChanged() { canvas.requestPaint() } }
                    Connections { target: theme; function onChanged() { canvas.requestPaint() } }
                    onPaint: {
                        const ctx = getContext("2d"), color = lane.modelData.color, stepped = lane.modelData.key === "light"
                        const top = lane.plotTop, bottom = top + lane.plotHeight, right = width - 4
                        ctx.reset()
                        ctx.fillStyle = win.tint(theme.foreground, 0.035)
                        ctx.fillRect(root.axisLeft, top, right - root.axisLeft, lane.plotHeight)
                        ctx.fillStyle = win.tint(theme.foreground, 0.08)
                        for (const n of root.nights)
                            ctx.fillRect(root.xFor(n[0]), top, (n[1] - n[0]) * root.perDay, lane.plotHeight)
                        // The marks of the axis
                        ctx.strokeStyle = win.tint(theme.foreground, 0.12)
                        ctx.lineWidth = 1
                        ctx.beginPath()
                        for (const t of axis.ticks) {
                            const x = Math.round(root.xFor(t.x)) + 0.5
                            ctx.moveTo(x, top)
                            ctx.lineTo(x, bottom)
                        }
                        ctx.stroke()

                        // Day by day: from lowest to highest, the mean as the line
                        const days = lane.days
                        for (let i = 0; i < days.length;) {
                            let end = i + 1
                            while (end < days.length && days[end][0] === days[end - 1][0] + 1)
                                ++end
                            const run = days.slice(i, end), alone = run.length === 1 || root.fine || stepped
                            // Through the middle of the days; steps where a day stands for itself.
                            const path = which => {
                                const out = []
                                for (const d of run) {
                                    if (alone)
                                        out.push([root.xFor(d[0]), lane.yFor(d[which])], [root.xFor(d[0] + 1), lane.yFor(d[which])])
                                    else
                                        out.push([root.xFor(d[0] + 0.5), lane.yFor(d[which])])
                                }
                                return out
                            }
                            if (!stepped) {
                                ctx.fillStyle = win.tint(color, 0.22)
                                ctx.beginPath()
                                path(3).concat(path(1).reverse()).forEach(p => ctx.lineTo(p[0], p[1]))
                                ctx.closePath()
                                ctx.fill()
                            }
                            ctx.strokeStyle = color
                            ctx.lineWidth = 2
                            ctx.beginPath()
                            path(2).forEach((p, n) => n === 0 ? ctx.moveTo(p[0], p[1]) : ctx.lineTo(p[0], p[1]))
                            ctx.stroke()
                            i = end
                        }

                        // The readings
                        ctx.strokeStyle = color
                        ctx.lineWidth = 2
                        ctx.lineJoin = "round"
                        ctx.beginPath()
                        let before = null
                        for (const p of lane.points) {
                            const x = root.xFor(p[0]), y = lane.yFor(p[1])
                            if (before === null || p[2]) {
                                ctx.moveTo(x, y)
                            } else {
                                if (stepped)
                                    ctx.lineTo(x, before)
                                ctx.lineTo(x, y)
                            }
                            before = y
                        }
                        ctx.stroke()

                        // The plan: dashes with the lamps on, dots with them off
                        ctx.strokeStyle = theme.foreground
                        ctx.lineWidth = 1.5
                        for (const line of lane.lines) {
                            ctx.setLineDash(line.on ? [4, 3] : [1.5, 2.5])
                            ctx.beginPath()
                            let last = null
                            for (const p of line.parts) {
                                const y = lane.yFor(p[2])
                                if (last === null || Math.abs(last - p[0]) > 0.0001)
                                    ctx.moveTo(root.xFor(p[0]), y)
                                else
                                    ctx.lineTo(root.xFor(p[0]), y)
                                ctx.lineTo(root.xFor(p[1]), y)
                                last = p[1]
                            }
                            ctx.stroke()
                        }
                        ctx.setLineDash([])
                    }
                }

                Repeater {
                    // The scale, finer where there is room.
                    model: root.large === "" ? 2 : 5
                    delegate: PlainLabel {
                        required property int index
                        readonly property real value: lane.extent[1] - index * (lane.extent[1] - lane.extent[0]) / (root.large === "" ? 1 : 4)
                        width: root.axisLeft - 6
                        horizontalAlignment: Text.AlignRight
                        y: lane.yFor(value) - height / 2
                        font.pixelSize: 11
                        color: theme.muted
                        text: win.fmt(value, lane.modelData.key === "vpd" ? (root.large === "" ? 1 : 2) : value % 1 === 0 ? 0 : 1)
                    }
                }

                ToolButton {
                    id: laneName
                    objectName: "timelineName:" + lane.modelData.key
                    x: root.axisLeft - 6
                    y: -1
                    height: 22
                    padding: 0
                    leftPadding: 6
                    rightPadding: 6
                    topInset: 0
                    bottomInset: 0
                    focusPolicy: Qt.TabFocus
                    font.pixelSize: 12
                    font.weight: Font.Medium
                    font.capitalization: Font.MixedCase
                    text: lane.modelData.name + (root.large === "" ? "  ⤢" : "  ⤡")
                    Accessible.name: lane.modelData.name + ", " + (root.large === "" ? qsTr("show large") : qsTr("show all curves"))
                    onClicked: root.large = root.large === "" ? lane.modelData.key : ""
                }
                // What stands under the pointer
                PlainLabel {
                    objectName: "timelineHover:" + lane.modelData.key
                    anchors.right: parent.right
                    anchors.rightMargin: 4
                    height: 21
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: 12
                    text: {
                        const time = mouse.time
                        if (isNaN(time))
                            return ""
                        const v = root.fine ? root.readingAt(lane.modelData.key, time) : null
                        if (v !== null)
                            return root.timeText(time) + "  " + root.number(lane.modelData, v)
                        const day = Math.floor(time), d = lane.days.find(d => d[0] === day)
                        if (d === undefined)
                            return ""
                        return root.dayAndMonth(day) + "  " + (d[1] === d[3] ? root.number(lane.modelData, d[2])
                            : root.number(lane.modelData, d[1]) + "–" + root.number(lane.modelData, d[3]))
                    }
                }
            }
        }

        // The dates below
        Item {
            id: axis
            y: chart.curvesTop + lanes.count * chart.laneHeight
            width: parent.width
            height: 18
            // [{x, text, wide (days it names)}]
            readonly property var ticks: {
                translator.language
                const out = []
                if (root.view === PlanTimeline.Day) {
                    for (let hour = 0; hour <= 24; hour += root.perDay > 700 ? 2 : 4)
                        out.push({x: root.from + history.placeOfClock(root.isoOf(root.from), hour * 60), text: hour + ":00", wide: 0})
                    return out
                }
                // Every so many days that the numbers keep apart.
                const every = [1, 2, 5, 7].find(n => n * root.perDay >= 24) || 7
                for (let day = root.from; day < root.to; ++day) {
                    const d = root.dateOf(day)
                    if (root.view === PlanTimeline.Week)
                        out.push({x: day, wide: 1, text: Qt.locale().standaloneDayName(d.getUTCDay(), Locale.ShortFormat) + " " + d.getUTCDate() + "."})
                    else if (root.view === PlanTimeline.Month) {
                        if ((d.getUTCDate() - 1) % every === 0)
                            out.push({x: day, wide: 1, text: d.getUTCDate() + "."})
                    } else if (d.getUTCDate() === 1 || day === root.from) {
                        const end = Math.min(root.to, root.axisOf(Date.UTC(d.getUTCFullYear(), d.getUTCMonth() + 1, 1)))
                        out.push({x: day, wide: end - day, text: root.monthName(day, (end - day) * root.perDay > 90 ? Locale.LongFormat : Locale.ShortFormat)})
                    }
                }
                return out
            }
            Repeater {
                model: axis.ticks
                delegate: PlainLabel {
                    required property var modelData
                    readonly property real centre: root.xFor(modelData.x + modelData.wide / 2)
                    visible: modelData.wide === 0 || implicitWidth <= Math.max(modelData.wide * root.perDay, 24)
                    x: Math.max(0, Math.min(axis.width - width, centre - width / 2))
                    y: 2
                    font.pixelSize: 11
                    color: theme.muted
                    text: modelData.text
                }
            }
        }

        component Mark: Rectangle {
            property real day
            visible: day >= root.from && day <= root.to
            x: root.xFor(day) - width / 2
            // Below the bars, whose names it would cross.
            y: chart.curvesTop
            height: axis.y - y
        }
        Mark { objectName: "timelinePointer"; visible: !isNaN(mouse.time) && !card.visible; day: isNaN(mouse.time) ? 0 : mouse.time; width: 1; color: win.tint(theme.foreground, 0.4) }
        Mark { objectName: "timelineNow"; day: root.now; width: 2; color: theme.accent }
        // The chosen day
        Rectangle {
            visible: card.visible
            x: root.view === PlanTimeline.Day ? root.xFor(root.chosen + root.pickedTime) - 1 : root.xFor(root.chosen)
            width: root.view === PlanTimeline.Day ? 2 : Math.max(2, root.perDay)
            y: chart.curvesTop
            height: axis.y - y
            color: win.tint(theme.foreground, 0.12)
            border.width: 1
            border.color: win.tint(theme.foreground, 0.6)
        }

        MouseArea {
            id: mouse
            objectName: "timelineMouse"
            // Below the names of the curves; for all bars, which are made
            // anew while one is dragged.
            z: -1
            anchors.fill: parent
            hoverEnabled: true
            property real time: NaN
            property string over: ""
            property string held: ""
            property bool moved: false
            property point start
            property int careDay
            preventStealing: held !== ""
            cursorShape: held !== "" && moved ? Qt.ClosedHandCursor : over !== "" ? Qt.OpenHandCursor : Qt.PointingHandCursor
            // The key of the work under the pointer, or empty.
            function careAt(x, y) {
                const lane = Math.floor((y - chart.barsTop) / chart.barHeight)
                const found = root.laid.bars.find(b => b.lane === lane && b.bar.kind === "care"
                    && x >= Math.min(b.x, b.nameX) - 2 && x <= Math.max(b.x + b.width, b.nameX + b.nameWidth) + 2)
                return found ? found.bar.key : ""
            }
            onPressed: event => {
                win.endTyping()
                chart.forceActiveFocus()
                held = careAt(event.x, event.y)
                moved = false
                start = Qt.point(event.x, event.y)
                if (held !== "")
                    careDay = root.cares.find(c => c.key === held).x
            }
            onPositionChanged: event => {
                if (!pressed) {
                    over = careAt(event.x, event.y)
                    time = event.x >= root.axisLeft && event.x <= width - 4 ? root.dayFor(event.x) : NaN
                    return
                }
                if (held === "")
                    return
                if (!moved) {
                    // A click with a shaky hand moves nothing.
                    if (Math.hypot(event.x - start.x, event.y - start.y) < 4)
                        return
                    moved = true
                    root.close()
                    plan.remember(held)
                }
                plan.moveCare(held, careDay + Math.round((event.x - start.x) / root.perDay))
            }
            onReleased: event => {
                const key = held, day = root.dayFor(event.x)
                held = ""
                if (key !== "") {
                    root.choose(root.cares.find(c => c.key === key).x)
                    root.pickedCare = key
                } else if (event.x >= root.axisLeft)
                    root.choose(Math.floor(day), day - Math.floor(day))
            }
            onCanceled: held = ""
            onExited: { over = ""; time = NaN }
        }

        // The chosen day, beside it
        Rectangle {
            id: card
            objectName: "timelineCard"
            readonly property real begins: root.xFor(root.view === PlanTimeline.Day ? root.chosen + root.pickedTime : root.chosen)
            readonly property real ends: root.view === PlanTimeline.Day ? begins : begins + root.perDay
            readonly property int gap: 8
            visible: root.picked !== "" && root.chosen >= root.from && root.chosen < root.to && !(mouse.held !== "" && mouse.moved)
            width: Math.min(290, chart.width)
            // On the side with room; on a narrow window as far off as it goes.
            x: ends + gap + width <= chart.width ? ends + gap : begins - gap - width >= 0 ? begins - gap - width
             : begins > chart.width / 2 ? 0 : chart.width - width
            y: chart.curvesTop + 4
            implicitHeight: cardColumn.implicitHeight + 20
            height: implicitHeight
            radius: Math.min(10, theme.radius)
            color: theme.surface
            border.width: 1
            border.color: win.tint(theme.foreground, 0.35)
            // Clicks on the card are not for the days behind it.
            MouseArea { anchors.fill: parent; hoverEnabled: true }

            ColumnLayout {
                id: cardColumn
                x: 12
                y: 10
                width: parent.width - 24
                spacing: 6

                readonly property int day: root.chosen
                readonly property int stage: { plan.revision; return root.stageOf(day) }
                readonly property var entry: { history.count; return root.measured[root.isoOf(day)] }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    PlainLabel {
                        id: cardTitle
                        objectName: "timelineCardTitle"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.weight: Font.Medium
                        text: {
                            translator.language
                            return Qt.locale().standaloneDayName(root.dateOf(cardColumn.day).getUTCDay(), Locale.LongFormat) + ", "
                                + win.dayText(root.isoOf(cardColumn.day))
                        }
                    }
                    ToolButton {
                        objectName: "timelineCardClose"
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        padding: 0
                        focusPolicy: Qt.TabFocus
                        text: "✕"
                        Accessible.name: qsTr("Close")
                        onClicked: root.close()
                    }
                }
                PlainLabel {
                    objectName: "timelineCardStage"
                    Layout.fillWidth: true
                    Layout.topMargin: -6
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: theme.muted
                    text: {
                        plan.revision
                        const x = cardColumn.day, day = cardColumn.stage === 1 ? x - plan.bloomAt + 1 : x + 1
                        return cardColumn.stage < 0 ? (x < 0 ? qsTr("Before this grow") : qsTr("After the planned time"))
                             : (cardColumn.stage === 1 ? qsTr("Flowering, day %1 (week %2)") : qsTr("Growth, day %1 (week %2)"))
                                   .arg(day).arg(Math.floor((day - 1) / 7) + 1)
                    }
                }
                Flow {
                    objectName: "timelineCardPhotos"
                    readonly property var list: root.photosByDate[root.isoOf(cardColumn.day)] || []
                    Layout.fillWidth: true
                    visible: list.length > 0
                    spacing: 4
                    Repeater {
                        model: parent.list
                        delegate: Thumb {
                            required property var modelData
                            photo: modelData
                            width: 62; height: 62
                        }
                    }
                }
                PlainLabel {
                    objectName: "timelineCardEvents"
                    Layout.fillWidth: true
                    visible: text !== ""
                    wrapMode: Text.Wrap
                    text: {
                        plan.revision
                        const x = cardColumn.day, out = []
                        if (cardColumn.stage < 0)
                            return ""
                        if (x !== plan.bloomAt || plan.flipped)
                            for (const c of plan.changes(x, x))
                                out.push(qsTr("New: %1").arg(root.changeText(c)))
                        for (const b of root.bars) {
                            if (b.from > x || b.to < x)
                                continue
                            if (b.kind === "window")
                                out.push(qsTr("In the window for the change to 12 hours"))
                            else if (b.kind === "harvest")
                                out.push((x <= b.solid ? qsTr("%1: harvest window") : qsTr("%1: after the harvest window, often still ripening")).arg(b.text))
                        }
                        return out.join("\n")
                    }
                }

                GridLayout {
                    id: table
                    // On a day the time that was clicked; else, and where the
                    // single readings are gone, the whole day.
                    readonly property bool moment: root.view === PlanTimeline.Day
                        && (cardColumn.entry === undefined || root.metrics.some(m => root.readings[m.key].length > 0))
                    readonly property real time: cardColumn.day + root.pickedTime
                    Layout.fillWidth: true
                    visible: cardColumn.entry !== undefined || cardColumn.stage >= 0
                    columns: 3
                    columnSpacing: 10
                    rowSpacing: 3
                    component Cell: PlainLabel { font.pixelSize: 12 }
                    Item { Layout.fillWidth: true; implicitHeight: 1 }
                    Cell {
                        objectName: "timelineCardWhen"
                        Layout.alignment: Qt.AlignRight
                        color: theme.muted
                        text: table.moment ? root.timeText(table.time) : cardColumn.day === root.today ? qsTr("So far") : qsTr("Measured")
                    }
                    Cell { Layout.alignment: Qt.AlignRight; color: theme.muted; text: qsTr("Plan") }
                    Repeater {
                        model: 4 * 3
                        delegate: Cell {
                            required property int index
                            readonly property var metric: root.metrics[Math.floor(index / 3)]
                            readonly property int column: index % 3
                            objectName: column === 0 ? "" : (column === 1 ? "timelineCardMeasured:" : "timelineCardPlan:") + metric.key
                            Layout.alignment: column === 0 ? Qt.AlignLeft : Qt.AlignRight
                            color: column === 0 ? theme.muted : theme.foreground
                            text: {
                                plan.revision
                                const key = metric.key, day = cardColumn.day
                                if (column === 0)
                                    return key === "temperature" ? qsTr("Temperature") : key === "humidity" ? qsTr("Humidity") : key === "vpd" ? qsTr("VPD") : qsTr("Light")
                                const unit = metric.unit === "" ? "" : " " + metric.unit
                                if (column === 2) {
                                    if (cardColumn.stage < 0)
                                        return "–"
                                    if (key === "light")
                                        return qsTr("%1, %2 h").arg(root.number(metric, root.planned("level", day))).arg(win.fmt(root.planned("hours", day), root.planned("hours", day) % 1 === 0 ? 0 : 1))
                                    const limits = plan.shownKeys().filter(k => k.startsWith(key)).map(k => root.planned(k, day))
                                    return limits.length === 0 ? "–" : (key === "vpd" ? "< " : "> ")
                                        + limits.filter((v, i) => limits.indexOf(v) === i).map(v => win.fmt(v, v % 1 === 0 ? 0 : 1)).join(" / ") + unit
                                }
                                if (table.moment) {
                                    const v = root.readingAt(key, table.time)
                                    if (v !== null)
                                        return key === "light" ? (v === 0 ? qsTr("off") : root.number(metric, v)) : root.number(metric, v) + unit
                                    return "–"
                                }
                                const entry = cardColumn.entry, v = root.daySpan(key, day)
                                if (key === "light")
                                    return entry === undefined || entry.lit === undefined ? "–"
                                        : entry.level === undefined ? qsTr("off")
                                        : qsTr("%1, %2 h").arg(entry.level).arg((entry.whole ? "" : "≥ ") + win.fmt(entry.lit, 1))
                                return v === null ? "–" : root.number(metric, v[0]) + "–" + root.number(metric, v[2]) + unit
                            }
                        }
                    }
                }
                PlainLabel {
                    objectName: "timelineCardNote"
                    Layout.fillWidth: true
                    visible: text !== ""
                    wrapMode: Text.Wrap
                    font.pixelSize: 12
                    color: theme.muted
                    text: cardColumn.day > root.today ? "" : cardColumn.entry === undefined ? qsTr("Nothing was recorded on this day.")
                        : cardColumn.day < root.today && !cardColumn.entry.whole ? qsTr("Only %1 hours were recorded.").arg(win.fmt(cardColumn.entry.hours, 1)) : ""
                }

                Repeater {
                    model: root.cares.length
                    delegate: CareRow {
                        required property int index
                        care: root.cares[index]
                        visible: Math.abs(care.x - root.chosen) <= care.span
                        prefix: "timeline:"
                        name: win.careName(care.key)
                        when: win.careText(care)
                        Layout.fillWidth: true
                    }
                }
                Button {
                    objectName: "timelineOpenDay"
                    visible: root.view !== PlanTimeline.Day
                    flat: true
                    focusPolicy: Qt.TabFocus
                    Layout.leftMargin: -8
                    text: qsTr("Open this day")
                    onClicked: root.openDay()
                }
            }
        }
    }

    Fold {
        title: qsTr("What the lines mean")
        SmallText {
            text: (root.fine ? qsTr("Coloured: measured. Dark ground: lamps off.") : qsTr("Coloured: mean of each day, shaded from lowest to highest."))
                  + " " + qsTr("Dashed: the plan with the lamps on, dotted: with them off. For temperature, humidity and VPD that is where the exhaust fan runs fast.")
                  + " " + qsTr("Defoliating and top-dressing can be dragged to other days.")
        }
    }
}
