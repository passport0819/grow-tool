import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The grow planned ahead, in two parts. The overview: what holds today, the
// change to 12 hours, the timeline, the work on the plants, the photos, and
// whether the plan sets the controller (DriveCard). The curves: the light and
// the exhaust fan's limits, whose points can be dragged.
ScrollView {
    id: page
    contentWidth: availableWidth

    property bool active: false
    // Which part is shown: 0 the overview, 1 the curves.
    property int part: 0
    // Nothing stays chosen where it cannot be seen.
    onPartChanged: { selected = null; timeline.close() }
    // The chosen point of all curves: {key, section, index}, or null.
    property var selected: null
    // What of the plan the curves show: 0 all, 1 growth, 2 flowering.
    property int view: 0

    readonly property bool canDrive: typeof driver !== "undefined"
    readonly property bool drives: canDrive && driver.on

    readonly property int viewFrom: { plan.revision; return view === 2 ? plan.bloomAt : 0 }
    readonly property int viewTo: { plan.revision; return view === 1 ? Math.max(1, plan.bloomAt) : plan.days }

    // A point that another change took away is not chosen any more.
    Connections {
        target: plan
        function onChanged() {
            const s = page.selected
            if (s !== null && !plan.points(s.key).some(p => p.section === s.section && p.index === s.index))
                page.selected = null
        }
    }

    Shortcut { sequence: "Ctrl+Z"; enabled: page.active && !win.typing; onActivated: page.undo() }

    function undo() { page.selected = null; plan.undo() }
    // To the photos that wait for an answer.
    function revealPhotos() { page.part = 0; win.scrollTo(page, photoLoader) }
    // Whether a card of the timeline was open: Escape closes that first.
    function closeCard() {
        const open = timeline.picked !== ""
        timeline.close()
        return open
    }

    function number(key, value) { return win.fmt(value, value % 1 === 0 ? 0 : plan.range(key).decimals) }
    function valueText(key, value) {
        const n = number(key, value)
        return key === "level" ? qsTr("level %1").arg(n) : key === "hours" ? qsTr("%1 hours").arg(n)
             : key.startsWith("temperature") ? n + " °C" : key.startsWith("humidity") ? n + " %" : n + " kPa"
    }
    // The light at the canopy, and what a day of it adds up to.
    function lightSum(level, hours) {
        const ppfd = light.ppfdAtLevel(level)
        return qsTr("about %1 µmol, %2 mol a day").arg(win.fmt(ppfd, 0)).arg(win.fmt(ppfd * hours * 3600 / 1e6, 1))
    }
    function lightText(x) { return lightSum(plan.valueAt("level", x), plan.valueAt("hours", x)) }
    function fanText(on, x) {
        const value = kind => valueText(kind + (on ? "On" : "Off"), valueOn(kind + (on ? "On" : "Off"), x))
        return (on ? plan.vpdWhenOn : plan.vpdWhenOff) ? qsTr("below %1 VPD").arg(value("vpd"))
            : qsTr("from %1 or %2").arg(value("temperature")).arg(value("humidity"))
    }
    function valueOn(key, x) { return x === plan.todayAt ? plan.valueToday(key) : plan.valueAt(key, x) }
    // What the plan says of an axis day.
    function planText(x) {
        return qsTr("Light: %1, %2 (%3)").arg(valueText("level", valueOn("level", x))).arg(valueText("hours", valueOn("hours", x)))
                                         .arg(lightSum(valueOn("level", x), valueOn("hours", x)))
            + "\n" + qsTr("Exhaust fast with lamps on: %1").arg(fanText(true, x))
            + "\n" + qsTr("Exhaust fast with lamps off: %1").arg(fanText(false, x))
    }
    function changeText(change) {
        const from = valueText(change.key, change.from), to = valueText(change.key, change.to)
        const lamps = change.key.endsWith("On") ? qsTr("lamps on") : qsTr("lamps off")
        const what = change.key === "level" || change.key === "hours" ? qsTr("Light")
            : qsTr("Exhaust, %1").arg(lamps)
        return qsTr("%1, %2 instead of %3").arg(what).arg(to).arg(from)
    }

    // The component definitions stand here, as both parts and every column use them.
    component Curve: PlanChart {
        objectName: "planChart"
        Layout.fillWidth: true
        viewFrom: page.viewFrom
        viewTo: page.viewTo
        selected: page.selected
        valueText: page.valueText
        onPicked: point => page.selected = point
    }
    component Clock: RowLayout {
        id: clock
        property string text
        property string key
        Layout.fillWidth: true
        spacing: 8
        PlainLabel { text: clock.text; Layout.fillWidth: true; wrapMode: Text.Wrap }
        TimeField {
            objectName: clock.key
            Accessible.name: clock.text
            minutes: { plan.revision; return plan.setting(clock.key) }
            onEdited: minutes => plan.setSetting(clock.key, minutes)
        }
    }
    component Rule: RowLayout {
        id: rule
        property string text
        property bool byVpd
        property string name
        signal chosen(bool byVpd)
        Layout.fillWidth: true
        spacing: 8
        PlainLabel { text: rule.text; Layout.preferredWidth: 90; wrapMode: Text.Wrap }
        StageChips {
            objectName: rule.name
            Layout.fillWidth: true
            names: [qsTr("°C and %"), qsTr("VPD")]
            current: rule.byVpd ? 1 : 0
            onPicked: index => { page.selected = null; rule.chosen(index === 1) }
        }
    }
    component Speeds: RowLayout {
        id: speeds
        property string text
        property string lamps
        Layout.fillWidth: true
        spacing: 6
        NumberField {
            objectName: "fanHigh" + speeds.lamps
            Layout.fillWidth: true
            label: speeds.text
            accessibleName: speeds.text
            unit: qsTr("otherwise")
            unitWidth: 64
            decimals: 0
            minimum: 0
            late: true   // the two levels move each other
            value: { plan.revision; return plan.setting(objectName) }
            onEdited: value => plan.setSetting(objectName, Math.round(value))
        }
        NumberField {
            objectName: "fanLow" + speeds.lamps
            Layout.fillWidth: false
            accessibleName: speeds.text + ", " + qsTr("otherwise")
            unitWidth: 0
            decimals: 0
            minimum: 0
            late: true   // the two levels move each other
            value: { plan.revision; return plan.setting(objectName) }
            onEdited: value => plan.setSetting(objectName, Math.round(value))
        }
    }

    ColumnLayout {
        width: page.availableWidth
        spacing: 16

        TapHandler { onTapped: win.endTyping() }

        // The two parts, where the grow is, and the way back from a change
        GridLayout {
            Layout.fillWidth: true
            Layout.topMargin: 16
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.maximumWidth: overview.Layout.maximumWidth
            columns: overview.count === 1 ? 2 : 3
            columnSpacing: 16
            rowSpacing: 8

            StageChips {
                objectName: "planPart"
                Layout.fillWidth: overview.count === 1
                Layout.columnSpan: overview.count === 1 ? 2 : 1
                Layout.preferredWidth: overview.count === 1 ? 1 : 380
                names: [qsTr("Overview"), qsTr("Curves and times")]
                current: page.part
                onPicked: index => page.part = index
            }
            PlainLabel {
                objectName: "planState"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 16
                font.weight: Font.Medium
                readonly property var info: { plan.revision; return plan.dayInfo(Math.max(0, plan.todayAt)) }
                text: (plan.flipped ? qsTr("Flowering, day %1 (week %2)") : qsTr("Growth, day %1 (week %2)"))
                          .arg(plan.flipped ? info.day : plan.todayAt + 1)
                          .arg(plan.flipped ? info.week : Math.floor(plan.todayAt / 7) + 1)
            }
            ChipButton {
                objectName: "planUndo"
                enabled: plan.canUndo
                text: qsTr("Undo")
                onClicked: page.undo()
            }
            WarningBox {
                Layout.columnSpan: parent.columns
                text: plan.saveError
            }
            // Beside the curves too, which stand on these days.
            WarningBox {
                Layout.columnSpan: parent.columns
                text: plan.growKnown ? "" : qsTr("The first day of the grow is not entered yet, so the days of growth are assumed. Enter it on the Setup page.")
            }
            // What the controller's card on the overview says, where a changed
            // curve would otherwise seem to go out.
            WarningBox {
                objectName: "driveWarning"
                Layout.columnSpan: parent.columns
                text: page.part === 0 || !page.canDrive ? ""
                    : driver.error !== "" ? driver.error
                    : driver.on && driver.inTheWay.length > 0
                      ? qsTr("Stopped: your group %1 is switched on for the same ports.").arg(driver.inTheWay.map(n => qsTr("“%1”").arg(n)).join(", ")) : ""
            }
        }

        // The overview
        Columns {
            id: overview
            visible: page.part === 0
            room: page.availableWidth

            // Now, and the change to 12 hours
            Block {
                column: overview.count === 3 ? 2 : 0

                CardPanel {
                    spacing: 6

                    Heading { text: qsTr("TODAY BY THE PLAN") }
                    PlainLabel {
                        objectName: "planToday"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: { plan.revision; return page.planText(plan.todayAt) }
                        lineHeight: 1.2
                    }
                    PlainLabel {
                        objectName: "planNext"
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        wrapMode: Text.Wrap
                        color: theme.muted
                        readonly property var changes: { plan.revision; return plan.nextChanges(3) }
                        text: changes.length > 0 ? changes.map(c => win.dayText(c.date) + ": " + page.changeText(c)).join("\n")
                            : plan.flipped ? qsTr("No more changes planned.") : qsTr("No more changes planned before flowering.")
                        lineHeight: 1.2
                    }
                    RowLayout {
                        visible: plan.flipped
                        Layout.fillWidth: true
                        spacing: 8
                        SmallText { text: qsTr("Flowering since %1.").arg(win.dayText(climate.bloomStart)) }
                        ChipButton {
                            objectName: "unflip"
                            visible: plan.canUnflip
                            text: qsTr("Take the change back")
                            onClicked: { page.selected = null; plan.unflip() }
                        }
                        ChipButton {
                            objectName: "bloomChange"
                            text: qsTr("Change")
                            Accessible.name: qsTr("Change the first day of flowering")
                            onClicked: win.showSetup("")
                        }
                    }
                }

                CardPanel {
                    visible: !plan.flipped
                    spacing: 12

                    Heading { text: qsTr("CHANGE TO 12 HOURS") }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        PlainLabel { text: qsTr("Change to 12 hours from"); Layout.fillWidth: true; wrapMode: Text.Wrap }
                        DateField {
                            objectName: "flipFrom"
                            Accessible.name: qsTr("Change to 12 hours from")
                            ahead: true
                            date: plan.flipFrom
                            onEdited: date => plan.flipFrom = date
                        }
                    }
                    NumberField {
                        objectName: "flipDays"
                        Layout.fillWidth: true
                        label: qsTr("Length of the window")
                        unit: qsTr("days")
                        decimals: 0
                        minimum: 1
                        value: plan.flipDays
                        onEdited: value => plan.flipDays = Math.round(value)
                    }
                    PlainLabel {
                        objectName: "flipWindow"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.muted
                        readonly property int first: { plan.revision; return win.daysUntil(plan.flipFrom) }
                        readonly property int last: { plan.revision; return win.daysUntil(plan.flipTo) }
                        readonly property string span: qsTr("%1 to %2").arg(win.dayText(plan.flipFrom)).arg(win.dayText(plan.flipTo))
                        text: (first > 1 ? qsTr("Window: %1, in %2 days.").arg(span).arg(first)
                             : first === 1 ? qsTr("Window: %1, from tomorrow.").arg(span)
                             : last >= 0 ? qsTr("Window: %1, open now.").arg(span)
                                         : qsTr("Window: %1, over.").arg(span))
                            + (plan.flipFromSet ? "" : " " + qsTr("Assumed: six weeks of growth."))
                    }
                    // The lamps tell when the nights got long, if that is so already.
                    RowLayout {
                        id: guess
                        objectName: "planGuess"
                        readonly property string date: { history.dayCount; return plan.flipped ? "" : climate.shortDaysSince(history) }
                        Layout.fillWidth: true
                        visible: date !== ""
                        spacing: 8
                        PlainLabel {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("By the lamp hours, flowering began on %1.").arg(win.dayText(guess.date))
                        }
                        Button {
                            objectName: "planGuessTake"
                            // Not highlighted: that would write white on a light accent.
                            Material.background: theme.accent
                            Material.foreground: theme.accentForeground
                            text: qsTr("Use this day")
                            onClicked: { climate.bloomStart = guess.date; climate.stage = 2 }
                        }
                    }
                    Button {
                        objectName: "flipNow"
                        Layout.fillWidth: true
                        Material.background: guess.visible ? undefined : theme.accent
                        Material.foreground: guess.visible ? undefined : theme.accentForeground
                        text: qsTr("Change to 12/12 now")
                        onClicked: { page.selected = null; plan.flipNow() }
                    }
                    PlainLabel {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.muted
                        font.pixelSize: 12
                        text: qsTr("The weeks of flowering count from the day you press this, and the stage becomes flowering on every page.") + " "
                            + (page.drives ? qsTr("The controller changes to the hours of flowering a minute later.") : qsTr("Set the lamps to 12 hours yourself."))
                    }
                }
            }

            // The grow over time, with what was measured, and the photos
            Block {
                // Side by side with two columns it stands below both others.
                place: overview.count === 2 ? 2 : 1
                span: Math.min(2, overview.count)

                CardPanel {
                    PlanTimeline {
                        id: timeline
                        objectName: "planTimeline"
                        Layout.fillWidth: true
                        colors: page.colors
                        changeText: page.changeText
                        fanAfterOn: page.drives ? driver.fanAfterOn : 0
                        fanAfterOff: page.drives ? driver.fanAfterOff : 0
                    }
                }

                // The photos from the phone: which are asked about, and what to do with them
                Loader {
                    id: photoLoader
                    Layout.fillWidth: true
                    active: typeof photos !== "undefined" && photos.available
                    visible: active
                    source: "qrc:/PhotoCard.qml"
                }
            }

            // The work on the plants, and the controller
            Block {
                place: overview.count === 2 ? 1 : 2
                column: overview.count - 1

                CardPanel {
                    spacing: 6

                    Heading { text: qsTr("CARE") }
                    Repeater {
                        model: page.careEntries.length
                        delegate: CareRow {
                            required property int index
                            care: page.careEntries[index]
                            name: win.careName(care.key)
                            when: win.careText(care)
                            Layout.fillWidth: true
                        }
                    }
                    SmallText { text: qsTr("A desktop notice comes two days ahead and on the day, from nine o'clock, until it is ticked. Drag the bars on the timeline to other days.") }
                }

                Loader {
                    Layout.fillWidth: true
                    active: page.canDrive
                    visible: active
                    sourceComponent: DriveCard { objectName: "driveCard" }
                }
            }
        }

        // The curves
        RowLayout {
            visible: page.part === 1
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.maximumWidth: overview.Layout.maximumWidth
            spacing: 16
            StageChips {
                objectName: "planView"
                Layout.fillWidth: overview.count === 1
                Layout.preferredWidth: overview.count === 1 ? 1 : 420
                names: [qsTr("Whole grow"), qsTr("Growth"), qsTr("Flowering")]
                current: page.view
                onPicked: index => { page.selected = null; page.view = index }
            }
            SmallText {
                visible: overview.count > 1
                text: qsTr("Hold a point and drag it. A click on the line adds a point, a right click removes one.")
            }
        }
        SmallText {
            visible: page.part === 1 && overview.count === 1
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            text: qsTr("Hold a point and drag it. A click on the line adds a point, a right click removes one.")
        }
        Columns {
            id: curves
            visible: page.part === 1
            room: page.availableWidth
            // Wide charts: a day is easier to hit.
            most: 2
            widest: 1020

            Block {

                CardPanel {
                    spacing: 8

                    Heading { text: qsTr("LIGHT") }
                    Curve {
                        title: qsTr("Light level")
                        keys: ["level"]
                        color: page.colors[0]
                        plotHeight: 130
                        showToday: true
                        moreText: (key, x) => page.lightText(x)
                    }
                    Curve {
                        title: qsTr("Hours of light a day")
                        keys: ["hours"]
                        color: page.colors[1]
                        axisHigh: 24
                        moreText: (key, x) => page.lightText(x)
                    }

                    Clock { key: "lampsOnGrowth"; text: qsTr("Lamps go on in growth at") }
                    Clock { key: "lampsOnBloom"; text: qsTr("Lamps go on in flowering at") }
                }

                CardPanel {
                    spacing: 8

                    Heading { text: qsTr("CARE AND HARVEST") }
                    CareLane {
                        objectName: "careLane"
                        Layout.fillWidth: true
                        viewFrom: page.viewFrom
                        viewTo: page.viewTo
                        color: page.colors[2]
                        nameOf: win.careName
                    }

                    HarvestLane {
                        objectName: "harvestLane"
                        Layout.fillWidth: true
                        color: page.colors[5]
                        viewFrom: page.viewFrom
                        viewTo: page.viewTo
                        nameOf: win.strainName
                    }
                    PlainLabel {
                        visible: climate.strains.length > 0
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.muted
                        font.pixelSize: 12
                        text: qsTr("Full bar: harvest window by the breeder. Dashed: %1 days more, as breeders often give too short a time.").arg(climate.lateDays)
                    }
                }
            }

            Block {
                place: 1
                column: curves.count - 1

                CardPanel {
                    spacing: 8

                    Heading { text: qsTr("EXHAUST FAN") }
                    Rule {
                        name: "ruleOn"
                        text: qsTr("Lamps on")
                        byVpd: plan.vpdWhenOn
                        onChosen: byVpd => plan.vpdWhenOn = byVpd
                    }
                    Rule {
                        name: "ruleOff"
                        text: qsTr("Lamps off")
                        byVpd: plan.vpdWhenOff
                        onChosen: byVpd => plan.vpdWhenOff = byVpd
                    }
                    Speeds { lamps: "On"; text: qsTr("Fast, lamps on") }
                    Speeds { lamps: "Off"; text: qsTr("Fast, lamps off") }
                    Curve {
                        visible: keys.length > 0
                        title: qsTr("Fast from this temperature (°C)") + page.lampText(keys)
                        keys: page.fanKeys("temperature")
                        names: page.lampNames(keys)
                        color: page.colors[2]
                        axisLow: 15
                        axisHigh: 35
                    }
                    Curve {
                        visible: keys.length > 0
                        title: qsTr("Fast from this humidity (%)") + page.lampText(keys)
                        keys: page.fanKeys("humidity")
                        names: page.lampNames(keys)
                        color: page.colors[3]
                        axisLow: 30
                        axisHigh: 90
                    }
                    Curve {
                        visible: keys.length > 0
                        title: qsTr("Fast below this VPD (kPa)") + page.lampText(keys)
                        keys: page.fanKeys("vpd")
                        names: page.lampNames(keys)
                        color: page.colors[4]
                        axisHigh: 2.4
                    }
                    SmallText {
                        visible: plan.vpdWhenOn === plan.vpdWhenOff
                        text: qsTr("Solid line: lamps on. Dashed line: lamps off.")
                    }
                }
            }

            Block {
                place: 2

                CardPanel {
                    spacing: 8

                    SmallText {
                        visible: !plan.flipped
                        text: qsTr("Grey: the window for the change. Flowering is drawn from its earliest day and moves along with it.")
                    }
                    Sources {
                        objectName: "planSources"
                        title: qsTr("Where the suggestions come from")
                        lines: [
                            qsTr("Light level: the lamp maker's ranges (seedlings up to 300, growth 300 to 600, flowering up to 1000 µmol). In flowering at most 50 µmol more a day (Fluence, a lamp maker)."),
                            qsTr("Hours: 18 in growth, 12 in flowering (Rodriguez-Morrison and others 2021)."),
                            qsTr("Temperature: what studies grew at, as none tested a range for each stage. Growth 25 ± 3 °C (Chandra and others 2011), flowering 22 to 26 °C by day and 17 to 22 °C at night (Westmoreland and others 2021, Llewellyn and others 2022). At 31 °C there were less cannabinoids than at 25 °C (Holweg and others 2025)."),
                            qsTr("Humidity in growth: 80 % for cuttings (Sae-Tang and others 2024, Ohio State University), then 70 % (Ahrens and others 2024)."),
                            qsTr("Humidity in flowering: below 50 % against grey mould (Oregon State and Utah State universities, for hemp)."),
                            qsTr("VPD: the low end of the ideal range on the VPD page. No study found tested the best VPD; the range lies where studies grew: 0.9 to 1.4 kPa in growth, 1.2 to 1.5 kPa mostly in flowering. Too low a VPD (0.05 to 0.6 kPa) gave 71 % less flower (Corredor-Perilla and others 2025)."),
                            qsTr("Defoliating and top-dressing: growers' practice, not proven. Around day 21 is what GrowWeedEasy advises, too; before flowering the advice goes from a week ahead (forums) to the day of the change. The one study found (Danziger and Bernstein 2021) cut the lower branches on the day of the change, or leaves three weeks before harvest: no more yield. In living soil GrowWeedEasy advises to take off little. For top-dressing no source gives a tested number of days."),
                            qsTr("Assumed, without a source: 14 days as a seedling, one level more a week in growth, stopping 10 % below the light limit, nights up to 25 °C in growth, late flowering from day 43 and 2 °C cooler, and ten weeks of flowering while no length is entered.")
                        ]
                    }
                }
            }
        }

        Item { implicitHeight: 8 }
    }

    readonly property var careEntries: { plan.revision; return plan.care() }

    // One colour for each curve, whichever of them are shown.
    readonly property var colors: { const p = theme.palette; return [0, 1, 2, 3, 4, 5].map(i => p[i % p.length]) }
    function fanKeys(kind) {
        const out = []
        if (plan.vpdWhenOn === (kind === "vpd"))
            out.push(kind + "On")
        if (plan.vpdWhenOff === (kind === "vpd"))
            out.push(kind + "Off")
        return out
    }
    function lampNames(keys) { return keys.map(k => k.endsWith("On") ? qsTr("Lamps on") : qsTr("Lamps off")) }
    function lampText(keys) { return keys.length === 1 ? ", " + (keys[0].endsWith("On") ? qsTr("lamps on") : qsTr("lamps off")) : "" }
}
