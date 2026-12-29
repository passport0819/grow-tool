import QtQuick

// What the tent page of the desktop and the phone both show: the tent's
// controller, the lamps, the lines of the history with their readings, and the
// words for them. Each lays it out its own way.
QtObject {
    // The lines shown in the history, by metric key (see History::series).
    property var metrics: ["temperature", "humidity"]
    // How far back the history goes; 0 is the whole grow, day by day.
    property real hours: 24
    readonly property var spans: [24, 168, 720, 0]
    readonly property var spanNames: [qsTr("24 hours"), qsTr("7 days"), qsTr("30 days"), qsTr("Whole grow")]
    readonly property bool wholeGrow: hours === 0
    // The whole grow starts on its first day, or with the oldest day line.
    readonly property real wholeFrom: {
        history.dayCount
        if (climate.growStartMs > 0)
            return climate.growStartMs
        return wholeGrow ? history.firstDay() : 0
    }
    readonly property real shownHours: {
        slot   // the charts move on with it, and their left end is to stay
        return wholeGrow ? Math.max(24, (Date.now() - (wholeFrom > 0 ? wholeFrom : Date.now())) / 3600000) : hours
    }
    // The air with the lamps on and off in the shown time (Climate::dayNight).
    readonly property var dayNight: {
        history.count; history.dayCount; climate.stage; climate.leafOffsets
        return climate.dayNight(history, hours, wholeFrom)
    }
    readonly property var controller: acinfinity.tentIndex >= 0 ? acinfinity.controllers[acinfinity.tentIndex] : null
    // The ports' numbers, "1,2,3": a string, as it stays the same when only
    // the readings change, so that what is shown for each is not made anew.
    readonly property string portNumbers: controller ? controller.ports.map(p => p.port).join(",") : ""
    readonly property bool lost: controller === null || acinfinity.status === 3
    // The lamps on ports 1 and 2 against the target range of the light page's stage.
    readonly property var lamps: { light.stage; light.levelPercents; return light.live(acinfinity.controllers) }
    readonly property string lightStageName: [qsTr("Cuttings"), qsTr("Vegetative"), qsTr("Flowering"), qsTr("Seedling")][light.stage]

    // The lamps at the time of the readings shown, as History::lit has it: 1
    // with a lamp on, 0 with none, -1 without a lamp port. One lamp is enough,
    // and an offline controller's last readings keep the lamps they had.
    readonly property int lit: {
        const c = controller
        const lamps = c ? c.ports.filter(p => (p.port === 1 || p.port === 2) && (p.online || !c.online)) : []
        return lamps.length === 0 ? -1 : lamps.some(p => p.speed > 0) ? 1 : 0
    }
    // The leaf offset that counts for the tent now.
    readonly property real leafOffset: lit === 0 ? climate.leafOffsetDark : climate.leafOffset

    // The air for the plants: the VPD at the leaf, and how good it is for the
    // stage, 0 (outside) to 3 (ideal), -1 without a reading.
    readonly property real leafVpd: {
        climate.leafOffsets
        return controller ? climate.leafVpdAt(controller.temperature, controller.humidity, lit) : NaN
    }
    readonly property int airZone: {
        climate.stage; climate.leafOffsets
        const c = controller
        return c && isFinite(c.temperature) && isFinite(c.humidity) ? climate.zoneAt(c.temperature, c.humidity, lit) : -1
    }
    readonly property string airZoneName: airZone < 0 ? "" : [qsTr("Outside"), qsTr("Acceptable"), qsTr("Good"), qsTr("Ideal")][airZone]

    // Which day it is; history.count: a new day shows with its first reading.
    readonly property int growDay: { history.count; climate.growStart; return climate.growDay() }
    readonly property int bloomDay: { history.count; climate.bloomStart; return climate.bloomDay() }
    readonly property string growText: bloomDay > 0 ? qsTr("Flowering, day %1 (week %2)").arg(bloomDay).arg(Math.ceil(bloomDay / 7))
                                     : growDay > 0 ? qsTr("Growth, day %1 (week %2)").arg(growDay).arg(Math.ceil(growDay / 7)) : ""

    // What needs a look, each empty while there is nothing to say.
    readonly property string lightDropText: {
        const drop = acinfinity.lightDrop
        return drop.at === undefined ? "" : qsTr("Light by weekday: on %1 at %2 the lamp falls back from level %3 to %4. Set the light automation to every day before then.")
            .arg(Qt.formatDate(drop.at, "d.M.")).arg(Qt.formatTime(drop.at, "HH:mm")).arg(drop.from).arg(drop.to)
    }
    readonly property bool lightOff: lamps.tooLow || lamps.tooHigh   // outside the target
    readonly property string lightOffText: lightOff
        ? (lamps.tooHigh ? qsTr("Light above the %1 range") : qsTr("Light below the %1 range")).arg(lightStageName) : ""
    readonly property string lightOffDetail: lightOff
        ? qsTr("Lamps at level %1 and %2 give about %3 µmol/m²/s; the target is %4 µmol/m²/s (SANlight support).")
              .arg(lamps.levels[0]).arg(lamps.levels[1]).arg(win.fmt(lamps.ppfd, 0))
              .arg(win.fmt(lamps.low, 0) + "–" + win.fmt(lamps.high, 0)) : ""
    readonly property string lostText: !lost ? ""
        : acinfinity.status === 1 ? qsTr("Connecting to the controller …")
        : acinfinity.status === 3 && acinfinity.message !== "" ? acinfinity.message
        : acinfinity.status === 2 ? qsTr("The controller sends no readings.")
                                  : qsTr("The controller of the tent is not connected yet.")

    // The time, for what is too old to go by.
    property real now: Date.now()
    property Timer ticker: Timer { interval: 15000; running: true; repeat: true; triggeredOnStart: true; onTriggered: now = Date.now() }
    readonly property int slot: Math.floor(now / 300000)   // changes every five minutes
    // Readings older than ten minutes say nothing about now.
    function isOld(date) { return isFinite(date.getTime()) && now - date.getTime() > 600000 }

    // The whole grow also has what only the lines of its days still know: a
    // pot or a device that has been gone for longer than readings are kept.
    readonly property var dayKeys: { history.dayCount; return wholeGrow ? history.dayKeys(wholeFrom) : [] }
    function withDays(numbers, prefix) {
        const all = numbers.map(n => Number(n))
        for (const key of dayKeys)
            if (key.startsWith(prefix) && all.indexOf(Number(key.slice(prefix.length))) < 0)
                all.push(Number(key.slice(prefix.length)))
        return all.sort((a, b) => a - b)
    }
    readonly property var ports: withDays(history.fanPorts, "fan:")
    readonly property var recordedKeys: ["temperature", "humidity", "vpd"]
            .concat(withDays(history.soilChannels, "soil:").map(c => "soil:" + c))
            .concat(history.hasRoom || dayKeys.some(key => key.startsWith("room")) ? ["roomTemperature", "roomHumidity"] : [])
            .concat(ports.map(p => "fan:" + p))
            // The lamps' light, worked out from the levels of ports 1 and 2;
            // last, so the other lines keep their colours.
            .concat(ports.indexOf(1) >= 0 && ports.indexOf(2) >= 0 ? ["light"] : [])
    // Lines asked for that have no readings yet: a pot that has just turned
    // up, a device that is not connected. A string, as it stays the same while
    // other lines come and go.
    readonly property string unrecorded: metrics.filter(key => recordedKeys.indexOf(key) < 0).join(",")
    // Every line the history can show, in a fixed order, each with its own colour.
    readonly property var metricChoices: {
        translator.language
        const keys = recordedKeys.concat(unrecorded === "" ? [] : unrecorded.split(","))
        const colors = theme.palette
        return keys.map((key, i) => Object.assign({key: key, color: colors[i % colors.length]}, metricInfo(key)))
    }

    function portName(port) {
        if (controller)
            for (const p of controller.ports)
                if (p.port === port && p.name)
                    return p.name
        return qsTr("Port %1").arg(port)
    }

    // Name, unit and decimals of a metric key.
    function metricInfo(key) {
        if (key === "temperature") return {name: qsTr("Temp."), unit: "°C", decimals: 1}
        if (key === "humidity") return {name: qsTr("Hum."), unit: "%", decimals: 0}
        if (key === "vpd") return {name: qsTr("VPD"), unit: "kPa", decimals: 2}
        if (key === "roomTemperature") return {name: qsTr("Room temp."), unit: "°C", decimals: 1}
        if (key === "roomHumidity") return {name: qsTr("Room hum."), unit: "%", decimals: 0}
        if (key.startsWith("soil:")) return {name: qsTr("Soil %1").arg(key.slice(5)), unit: "%", decimals: 0}
        if (key === "light") return wholeGrow ? {name: qsTr("Light per day"), unit: "mol/m²", decimals: 1}
                                              : {name: qsTr("Light"), unit: "µmol", decimals: 0}
        if (key.startsWith("fan:")) return {name: portName(Number(key.slice(4))), unit: qsTr("level"), decimals: 0}
        return {name: key, unit: "", decimals: 1}
    }

    // The chosen lines grouped by unit: one chart per unit, lines of the same
    // unit drawn over each other, told apart by colour and dash.
    readonly property var metricGroups: {
        const groups = []
        for (const choice of metricChoices) {
            if (metrics.indexOf(choice.key) < 0)
                continue
            let group = groups.find(g => g.unit === choice.unit)
            if (!group) {
                group = {unit: choice.unit, decimals: choice.decimals, fan: choice.key.startsWith("fan:"),
                         light: choice.key === "light", keys: []}
                groups.push(group)
            }
            group.keys.push(choice)
        }
        return groups
    }

    function toggleMetric(key) {
        const i = metrics.indexOf(key)
        if (i < 0)
            metrics = metrics.concat([key])
        else if (metrics.length > 1)   // one line stays
            metrics = metrics.filter(k => k !== key)
    }

    function value(v, decimals, unit) {
        return (v === undefined || v === null || !isFinite(v)) ? "–" : win.fmt(v, decimals) + unit
    }

    function age(date) {
        translator.language
        if (!date || isNaN(date.getTime()))
            return ""
        const today = date.toDateString() === new Date(now).toDateString()
        return qsTr("as of %1").arg(date.toLocaleString(Qt.locale(), today ? "HH:mm" : "d.M. HH:mm"))
    }

    function clock(minutes) {
        const h = Math.floor(minutes / 60) % 24, m = minutes % 60
        return (h < 10 ? "0" : "") + h + ":" + (m < 10 ? "0" : "") + m
    }

    // One automation entry as one line, e.g. "10:00–16:00 · VPD · VPD above 1.1 kPa · speed 0–3".
    function automationText(a) {
        translator.language
        const parts = [a.allDay ? qsTr("all day") : clock(a.begin) + "–" + clock(a.end)]
        if (!a.everyDay) {
            // Bit 0 is Monday, bit 6 Sunday.
            const names = [qsTr("Mon"), qsTr("Tue"), qsTr("Wed"), qsTr("Thu"), qsTr("Fri"), qsTr("Sat"), qsTr("Sun")]
            parts[0] += " " + (a.days === 0 ? qsTr("(no day)")
                                            : names.filter((n, i) => a.days & (1 << i)).join(", "))
        }
        const modes = { 1: qsTr("On"), 2: qsTr("Off"), 4: qsTr("Auto"), 6: qsTr("VPD"), 100: qsTr("Target") }
        parts.push(modes[a.mode] !== undefined ? modes[a.mode] : qsTr("Program %1").arg(a.mode))
        const has = v => v !== undefined && v !== null && isFinite(v)
        if (has(a.targetTemp)) parts.push(qsTr("temperature %1").arg(value(a.targetTemp, 0, " °C")))
        if (has(a.targetHumidity)) parts.push(qsTr("humidity %1").arg(value(a.targetHumidity, 0, " %")))
        if (has(a.tempAbove)) parts.push(qsTr("above %1").arg(value(a.tempAbove, 0, " °C")))
        if (has(a.tempBelow)) parts.push(qsTr("below %1").arg(value(a.tempBelow, 0, " °C")))
        if (has(a.humidityAbove)) parts.push(qsTr("above %1").arg(value(a.humidityAbove, 0, " %")))
        if (has(a.humidityBelow)) parts.push(qsTr("below %1").arg(value(a.humidityBelow, 0, " %")))
        if (has(a.vpdAbove)) parts.push(qsTr("VPD above %1").arg(value(a.vpdAbove, 1, " kPa")))
        if (has(a.vpdBelow)) parts.push(qsTr("VPD below %1").arg(value(a.vpdBelow, 1, " kPa")))
        if (a.mode === 1)
            parts.push(qsTr("speed %1").arg(a.onSpeed))
        else if (a.mode !== 2)
            parts.push(qsTr("speed %1–%2").arg(a.offSpeed).arg(a.onSpeed))
        return a.group + ": " + parts.join(" · ")
    }

    // The readings of one line in the shown time.
    function pointsOf(key) {
        if (wholeGrow)
            return key === "light" ? light.dliSeries(history, wholeFrom) : history.daySeries(key, wholeFrom)
        return key === "light" ? light.ppfdSeries(history, hours) : history.series(key, hours, climate.leafOffsets)
    }
    function statsOf(key) {
        if (wholeGrow)
            return key === "light" ? light.dliStats(history, wholeFrom) : history.dayStats(key, wholeFrom)
        return key === "light" ? light.ppfdStats(history, hours) : history.stats(key, hours, climate.leafOffsets)
    }

    // The last 24 hours of a line, whatever the history shows.
    function recent(key) { return history.series(key, 24, climate.leafOffsets) }

    function refreshAll() {
        acinfinity.refresh()
        ecowitt.refresh()
    }
}
