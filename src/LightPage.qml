import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Two lamps on ports 1 and 2 (example setup: SANlight EVO 3-60): the level they run at, the
// light that gives at the canopy, the daily light planned and measured, and
// the light levels the lamp maker and studies name per growth stage.
ScrollView {
    id: page
    contentWidth: availableWidth

    property bool active: false
    property alias tableOpen: table.open
    // Moves "today so far" on while the page is open.
    property real now: Date.now()

    readonly property string title: qsTr("Light")
    // In the shown order: seedling first (see Light::StageOrder).
    readonly property var stageNames: [qsTr("Seedling"), qsTr("Cuttings"), qsTr("Vegetative"), qsTr("Flowering")]
    // By the stage number saved in light.json (0 cuttings … 3 seedling).
    readonly property string stageName: [qsTr("Cuttings"), qsTr("Vegetative"), qsTr("Flowering"), qsTr("Seedling")][light.stage]
    readonly property var helpRows: [
        ["↑ ↓", qsTr("Lamp level ±1")],
        ["← →", qsTr("Light hours ±0.5 h")],
        ["S", qsTr("Next growth stage")]
    ]

    readonly property var lamps: { light.stage; light.levelPercents; return light.live(acinfinity.controllers) }
    readonly property var yesterday: { history.count; light.levelPercents; return light.measuredDli(history, 1, page.now) }
    readonly property var today: { history.count; light.levelPercents; return light.measuredDli(history, 0, page.now) }

    // Per stage by saved number: [low, high] µmol/m²/s; high NaN = open.
    // (a) The lamp maker's support, table for cannabis, not published.
    readonly property var supportBand: [[50, 200], [300, 600], [550, NaN], [100, 300]][light.stage]
    // (b) What the lamp maker publishes, with where; null where nothing was found.
    readonly property var publishedBand: [
        null,
        [360, 440, qsTr("tent calculator, growth: 400 ±10 %")],
        [540, 660, qsTr("tent calculator, flowering: 600 ±10 %; without extra CO₂ up to about 900, over 1000 can harm")],
        [160, 200, qsTr("germination test with a FLEX II 25")]
    ][light.stage]

    // [what, ppfd low, ppfd high, hours in that work, source] per stage.
    readonly property var references: [
        [
            [qsTr("Fluence (lamp maker), cuttings"), 200, 300, NaN, "fluence"]
        ],
        [
            [qsTr("Rodriguez-Morrison et al. 2021, vegetative phase"), 425, 425, 18, "rm2021"],
            [qsTr("Llewellyn et al. 2022, before flowering"), 600, 600, 16, "ll2022"],
            [qsTr("Fluence (lamp maker), before flowering"), 450, 600, NaN, "fluence"]
        ],
        [
            [qsTr("Llewellyn et al. 2022, flowering"), 600, 1000, 12, "ll2022"],
            [qsTr("Rodriguez-Morrison et al. 2021: yield rose evenly up to"), 1800, 1800, 12, "rm2021"],
            [qsTr("Fluence (lamp maker), flowering with high-output lamps"), 1200, 1800, NaN, "fluence"]
        ],
        []
    ][light.stage]

    function clamp(value, low, high) { return Math.max(low, Math.min(high, value)) }
    function setLevel(value) { light.level = clamp(Math.round(value), 0, 10) }
    function setHours(value) { light.hours = clamp(Math.round(value * 2) / 2, 0, 24) }
    function range(low, high, decimals) {
        if (isNaN(high))
            return qsTr("over %1").arg(win.fmt(low, decimals))
        return low === high ? win.fmt(low, decimals) : win.fmt(low, decimals) + "–" + win.fmt(high, decimals)
    }
    function measuredText(day) {
        if (day.coveredHours < 0.05)
            return qsTr("no lamp levels recorded")
        return qsTr("%1 mol/m²/d · lamps on %2 h · readings for %3 of %4 h")
                   .arg(win.fmt(day.dli, 1)).arg(win.fmt(day.litHours, 1))
                   .arg(win.fmt(day.coveredHours, 1)).arg(win.fmt(day.dayHours, 1))
    }

    Timer { interval: 60000; repeat: true; running: page.active; onTriggered: page.now = Date.now() }
    onActiveChanged: if (active) now = Date.now()

    Shortcut { sequence: "Up"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setLevel(light.level + 1) }
    Shortcut { sequence: "Down"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setLevel(light.level - 1) }
    Shortcut { sequence: "Right"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setHours(light.hours + 0.5) }
    Shortcut { sequence: "Left"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setHours(light.hours - 0.5) }
    Shortcut { sequence: "S"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: light.stageIndex = (light.stageIndex + 1) % 4 }

    ColumnLayout {
        width: page.availableWidth
        spacing: 16

        TapHandler { onTapped: win.endTyping() }

        Columns {
            id: grid
            Layout.topMargin: 16
            room: page.availableWidth
            most: 2

            Block {
                WarningBox { objectName: "lightSaveError"; text: light.saveError }

                CardPanel {
                    spacing: 20

                    StageChips {
                        Layout.fillWidth: true
                        names: page.stageNames
                        current: light.stageIndex
                        onPicked: index => light.stageIndex = index
                    }

                    TargetSlider {
                        Layout.fillWidth: true
                        label: qsTr("Lamp level (both lamps)")
                        bandText: qsTr("in target range")
                        valueText: qsTr("Level %1 · %2 µmol").arg(light.level).arg(win.fmt(light.ppfd, 0))
                        from: 0; to: 10; stepSize: 1
                        value: light.level
                        // Reading levelPercents makes these follow the level table.
                        bandFrom: { light.levelPercents; return light.levelFor(light.targetLow) }
                        bandTo: { light.levelPercents; return light.levelFor(light.targetHigh) }
                        inBand: light.ppfd >= light.targetLow && light.ppfd <= light.targetHigh
                        scaleStart: "0"
                        scaleMiddle: qsTr("Target %1 µmol").arg(page.range(light.targetLow, light.targetHigh, 0))
                        scaleEnd: "10"
                        onMoved: value => page.setLevel(value)
                    }

                    TargetSlider {
                        Layout.fillWidth: true
                        label: qsTr("Light hours per day")
                        valueText: win.fmt(light.hours, 1) + " h"
                        showBand: false
                        from: 0; to: 24; stepSize: 0.5
                        value: light.hours
                        scaleStart: "0"
                        scaleEnd: "24 h"
                        onMoved: value => page.setHours(value)
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        visible: page.lamps.known
                        text: qsTr("Now: lamp 1 at level %1, lamp 2 at level %2 = %3 µmol/m²/s")
                                  .arg(page.lamps.known ? page.lamps.levels[0] : 0)
                                  .arg(page.lamps.known ? page.lamps.levels[1] : 0)
                                  .arg(win.fmt(page.lamps.ppfd, 0))
                        color: page.lamps.tooLow || page.lamps.tooHigh ? theme.warning : theme.foreground
                    }
                }

                CardPanel {
                    spacing: 8

                    Fold {
                        id: table
                        objectName: "levelTable"
                        title: qsTr("Level table: assumption or measured")

                        SmallText {
                            text: qsTr("%1 µmol/m²/s at level 10 on average (SANlight support for the example setup). Assumption: level N gives N × 10 % of that; measured values replace it below.")
                                      .arg(win.fmt(light.fullPpfd, 0))
                        }
                        SmallText { text: qsTr("Share of full power per level. Measure it with a power meter at the socket: watts at that level ÷ watts at level 10 × 100. A measured value replaces the assumption N × 10 % for that level.") }

                        Repeater {
                            model: page.tableOpen ? 10 : 0
                            delegate: RowLayout {
                                id: levelRow
                                required property int index
                                readonly property int level: index + 1
                                readonly property bool measured: light.measuredLevels[level] === true
                                Layout.fillWidth: true
                                spacing: 8
                                NumberField {
                                    Layout.fillWidth: true
                                    label: qsTr("Level %1").arg(levelRow.level) + (levelRow.measured ? "" : "  · " + qsTr("assumption"))
                                    unit: { light.levelPercents; return "%  = " + win.fmt(light.ppfdAtLevel(levelRow.level), 0) + " µmol" }
                                    unitWidth: 110
                                    value: light.levelPercents[levelRow.level]
                                    decimals: 0
                                    minimum: 0
                                    onEdited: value => light.setMeasuredPercent(levelRow.level, Math.min(100, value))
                                }
                                PlainLabel {
                                    text: qsTr("reset")
                                    color: theme.accent
                                    font.pixelSize: 12
                                    opacity: levelRow.measured ? 1 : 0
                                    MouseArea {
                                        anchors.fill: parent
                                        enabled: levelRow.measured
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: light.setMeasuredPercent(levelRow.level, NaN)
                                    }
                                }
                            }
                        }

                    }
                }
            }

            Block {
                place: 1
                column: grid.count - 1

                CardPanel {
                    color: Qt.tint(theme.surface, win.tint(theme.accent, 0.12))
                    border.width: 0
                    spacing: 12

                    Heading { text: qsTr("DAILY LIGHT") }

                    PlainLabel {
                        text: win.fmt(light.dli, 1) + " mol/m²/d"
                        font.pixelSize: 32
                        font.weight: Font.Medium
                        color: theme.accent
                    }

                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.tint(theme.foreground, 0.12) }

                    PlainLabel { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Measured from the lamp levels in the history"); font.weight: Font.Medium }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 12
                        rowSpacing: 4
                        PlainLabel { text: qsTr("Yesterday"); color: theme.muted }
                        PlainLabel { Layout.fillWidth: true; wrapMode: Text.Wrap; text: page.measuredText(page.yesterday) }
                        PlainLabel { text: qsTr("Today so far"); color: theme.muted }
                        PlainLabel { Layout.fillWidth: true; wrapMode: Text.Wrap; text: page.measuredText(page.today) }
                    }
                }

                CardPanel {
                    spacing: 8

                    Fold {
                        objectName: "lightStudies"
                        title: qsTr("What makers and studies say")
                        // How the daily light is worked out
                        SmallText {
                            text: qsTr("%1 µmol/m²/s × %2 h × 3600 s ÷ 1 000 000")
                                      .arg(win.fmt(light.ppfd, 0)).arg(win.fmt(light.hours, 1))
                                  + " = " + win.fmt(light.dli, 1) + " mol/m²/d"
                        }
                        PlainLabel {
                            text: qsTr("Light for %1").arg(page.stageName)
                            font.weight: Font.Medium
                        }

                        PlainLabel {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("SANlight support (not published): %1 µmol/m²/s").arg(page.range(page.supportBand[0], page.supportBand[1], 0))
                        }
                        PlainLabel {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: page.publishedBand
                                  ? qsTr("SANlight published: %1 µmol/m²/s (%2)").arg(page.range(page.publishedBand[0], page.publishedBand[1], 0)).arg(page.publishedBand[2])
                                  : qsTr("SANlight published: no figure found for this stage")
                        }
                        PlainLabel {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.muted
                            font.pixelSize: 12
                            visible: light.hours > 0
                            text: qsTr("With your %1 h the support's range is %2 mol/m²/d.")
                                      .arg(win.fmt(light.hours, 1))
                                      .arg(page.range(light.dliAt(page.supportBand[0], light.hours),
                                                      isNaN(page.supportBand[1]) ? NaN : light.dliAt(page.supportBand[1], light.hours), 1))
                        }

                        Repeater {
                            model: page.references
                            delegate: ColumnLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 2
                                PlainLabel {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: modelData[0] + ": " + page.range(modelData[1], modelData[2], 0) + " µmol/m²/s"
                                          + (isNaN(modelData[3]) ? "" : qsTr(" at %1 h = %2 mol/m²/d")
                                                .arg(modelData[3])
                                                .arg(page.range(light.dliAt(modelData[1], modelData[3]), light.dliAt(modelData[2], modelData[3]), 1)))
                                }
                                PlainLabel {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    color: theme.muted
                                    font.pixelSize: 12
                                    visible: light.hours > 0
                                    text: qsTr("With your %1 h that is %2 mol/m²/d.")
                                              .arg(win.fmt(light.hours, 1))
                                              .arg(page.range(light.dliAt(modelData[1], light.hours), light.dliAt(modelData[2], light.hours), 1))
                                          + (isNaN(modelData[3]) ? ""
                                             : " " + qsTr("The same daily light in your hours needs %1 µmol/m²/s.")
                                                   .arg(page.range(light.ppfdFor(light.dliAt(modelData[1], modelData[3])),
                                                                   light.ppfdFor(light.dliAt(modelData[2], modelData[3])), 0)))
                                }
                            }
                        }
                        SmallText { text: qsTr("These are light levels from the lamp maker and from trials, not promises. More light only helps when temperature, CO₂, water and nutrients keep up.") }
                    }
                    Sources {
                        objectName: "lightSources"
                        lines: [
                    qsTr("Worked out for an example setup: two SANlight EVO 3-60 on ports 1 and 2, 45 cm above the plants in a 120 × 60 cm tent. Shows the level they run at, the light at the canopy and how much light the plants get per day."),
                    qsTr("Readings more than 15 minutes apart are not bridged; hours without readings count as unknown, not as dark."),
                    qsTr("Formula: DLI = PPFD × hours × 3600 ÷ 1 000 000, Virginia Tech extension SPES-720 (<a href=\"https://pubs.ext.vt.edu/SPES/spes-720/spes-720.html\">pubs.ext.vt.edu</a>)."),
                    qsTr("1120 µmol/m²/s at full power: figure from SANlight support, not published, for the example setup of 2 × EVO 3-60 on 1.2 × 0.6 m, 45 cm above the canopy; average over the area, proportional when dimmed (80 % = 896). An EVO 3 (series 1.5) has 200 W and 545 µmol/s (<a href=\"https://sanlight.com/wp-content/uploads/2023/08/datasheet-evo-series-15-de-en-2.pdf\">datasheet</a>)."),
                    qsTr("Level → power is an assumption: AC Infinity publishes no voltage per level for its dimming output (adapter AC-ADL7), warns that some lamps only react from 1 V, and one buyer saw light only from level 5. How a lamp follows 0–10 V depends on its maker. Measure it if it matters."),
                    qsTr("Target ranges for cannabis by stage (seedling 100–300, cuttings 50–200, vegetative 300–600, flowering over 550 µmol/m²/s): a table from SANlight support, not published. The tent warns outside these ranges, in flowering above 1000."),
                    qsTr("SANlight published: tent calculator 400 for growth and 600 for flowering, ±10 % (<a href=\"https://tool.sanlight.com\">tool.sanlight.com</a>); seedlings 160–200 in a germination test (<a href=\"https://sanlight.com/en/news/germination-with-the-sanlight-flex-ii-25-final/\">sanlight.com</a>); without extra CO₂ up to about 900 in flowering, over 1000 can harm (<a href=\"https://sanlight.com/en/news/par-test-and-ppfd-plots-of-the-sanlight-evo-series/\">sanlight.com</a>). Read 10 Dec 2026."),
                    qsTr("Rodriguez-Morrison, Llewellyn and Zheng 2021, Frontiers in Plant Science (<a href=\"https://pmc.ncbi.nlm.nih.gov/articles/PMC8144505\">PMC8144505</a>): vegetative phase at 425 µmol/m²/s for 18 h; in flowering (12 h) yield rose in a straight line from 120 to 1800 µmol/m²/s without levelling off. A dose-response trial, not a recommendation."),
                    qsTr("Llewellyn et al. 2022, Frontiers in Plant Science (<a href=\"https://pmc.ncbi.nlm.nih.gov/articles/PMC9551646/\">PMC9551646</a>): about 600 µmol/m²/s for 16 h before flowering, then 600, 800 and 1000 µmol/m²/s for 12 h."),
                    qsTr("Fluence, a maker of grow lamps (<a href=\"https://fluence-led.com/?p=991\">fluence-led.com</a>): 200–300 µmol/m²/s for cuttings, 450–600 before flowering, 1200–1800 in flowering with high-output lamps. A manufacturer's figures."),
                    qsTr("No study or university page was found with light levels for seedlings or a cannabis-specific DLI table.")
                        ]
                    }
                }
            }
        }

        Item { implicitHeight: 8 }
    }
}
