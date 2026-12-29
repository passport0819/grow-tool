import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Vapour pressure deficit at the leaf, with the guide bands and chart of the
// Pulse Grow "VPD Chart Maker and Calculator" spreadsheet.
ScrollView {
    id: page
    contentWidth: availableWidth

    // Only the visible page reacts to its keyboard shortcuts.
    property bool active: false
    // Used with fingers, on the phone.
    property bool touch: false
    property bool sourcesShown: true
    // Air values come from the controller; the sliders only show them.
    readonly property bool live: climate.followController && acinfinity.status === 2
                                 && gives(acinfinity.controllers[acinfinity.tentIndex])
    // The tent's controller, the one the values are taken from.
    function gives(c) { return c !== undefined && c.online && isFinite(c.temperature) && isFinite(c.humidity) }

    readonly property string title: qsTr("VPD")
    readonly property var stageNames: [qsTr("Cuttings"), qsTr("Vegetative"), qsTr("Flowering")]
    // One stage for this and the Light page, in the Light page's order;
    // seedlings count as cuttings here.
    readonly property var chipNames: [qsTr("Seedling"), qsTr("Cuttings"), qsTr("Vegetative"), qsTr("Flowering")]
    readonly property var zoneNames: [qsTr("Outside"), qsTr("Acceptable"), qsTr("Good"), qsTr("Ideal")]
    readonly property var helpRows: [
        ["↑ ↓", qsTr("Air temperature ±0.5 °C (with Shift ±2)")],
        ["← →", qsTr("Humidity ±1 % (with Shift ±5)")],
        ["S", qsTr("Next growth stage")]
    ]

    function clamp(value, low, high) { return Math.max(low, Math.min(high, value)) }
    function setAir(value) { climate.airTemperature = clamp(Math.round(value * 2) / 2, 10, 45) }
    function setHumidity(value) { climate.humidity = clamp(Math.round(value), 0, 100) }

    // The four zones as shades of the theme's accent, so the chart follows
    // every Omarchy theme, including monochrome ones.
    function zoneColor(zone) {
        return zone === 3 ? theme.accent
             : zone === 2 ? win.tint(theme.accent, 0.55)
             : zone === 1 ? win.tint(theme.accent, 0.25)
             : win.tint(theme.foreground, 0.06)
    }

    function range(low, high, decimals) {
        return win.fmt(low, decimals) + "–" + win.fmt(high, decimals)
    }

    // Whole percent values inside the ideal range, so every number shown is
    // rated ideal on the slider; one decimal when no whole value fits.
    function humidityRange(low, high) {
        const from = Math.ceil(low), to = Math.floor(high)
        return from <= to ? range(from, to, 0) : range(low, high, 1)
    }

    Shortcut { sequence: "Up"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: if (!page.live) page.setAir(climate.airTemperature + 0.5) }
    Shortcut { sequence: "Down"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: if (!page.live) page.setAir(climate.airTemperature - 0.5) }
    Shortcut { sequence: "Shift+Up"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: if (!page.live) page.setAir(climate.airTemperature + 2) }
    Shortcut { sequence: "Shift+Down"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: if (!page.live) page.setAir(climate.airTemperature - 2) }
    Shortcut { sequence: "Right"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: if (!page.live) page.setHumidity(climate.humidity + 1) }
    Shortcut { sequence: "Left"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: if (!page.live) page.setHumidity(climate.humidity - 1) }
    Shortcut { sequence: "Shift+Right"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: if (!page.live) page.setHumidity(climate.humidity + 5) }
    Shortcut { sequence: "Shift+Left"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: if (!page.live) page.setHumidity(climate.humidity - 5) }
    Shortcut { sequence: "S"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: light.stageIndex = (light.stageIndex + 1) % 4 }

    ColumnLayout {
        width: page.availableWidth
        spacing: 16

        TapHandler { onTapped: win.endTyping() }

        Columns {
            id: grid
            Layout.topMargin: 16
            room: page.availableWidth

            Block {
                WarningBox { text: climate.saveError }

                CardPanel {
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        Heading { text: qsTr("CHART") }
                        PlainLabel {
                            text: qsTr("%1, leaf %2 °C").arg(page.stageNames[climate.stage])
                                                        .arg((climate.leafOffsetNow > 0 ? "+" : "") + win.fmt(climate.leafOffsetNow, 1))
                                  + (climate.leafOffsetDarkSet ? ", " + (climate.lampsOn ? qsTr("lamps on") : qsTr("lamps off")) : "")
                            color: theme.muted
                            font.pixelSize: 12
                        }
                    }

                    VpdChart {
                        id: chart
                        z: 1   // what is read may reach over the legend
                        Layout.fillWidth: true
                        zoneColor: page.zoneColor
                        pickable: !page.live
                        touch: page.touch
                        viewport: page
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: 12
                        Repeater {
                            model: [3, 2, 1, 0]
                            delegate: Row {
                                required property int modelData
                                spacing: 6
                                Rectangle {
                                    width: 12; height: 12
                                    anchors.verticalCenter: parent.verticalCenter
                                    radius: Math.min(3, theme.radius)
                                    color: page.zoneColor(modelData)
                                    border.width: modelData === 0 ? 1 : 0
                                    border.color: win.tint(theme.foreground, 0.3)
                                }
                                PlainLabel {
                                    font.pixelSize: 12
                                    color: theme.muted
                                    text: modelData === 0
                                          ? page.zoneNames[0]
                                          : page.zoneNames[modelData] + " " + page.range(climate.bands[6 - 2 * modelData],
                                                                                          climate.bands[7 - 2 * modelData], 2)
                                }
                            }
                        }
                    }

                    PlainLabel {
                        visible: chart.trail.length > 1
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.muted
                        font.pixelSize: 12
                        text: qsTr("The line is the tent over the last 24 hours: solid with the lamps on, dotted with them off.")
                    }

                    PlainLabel {
                        visible: page.touch || chart.pickable
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.muted
                        font.pixelSize: 12
                        text: !page.touch ? qsTr("Click the chart to take its temperature and humidity.")
                            : chart.pickable ? qsTr("Run a finger over the chart to read its values; a tap takes the temperature and humidity.")
                                             : qsTr("Run a finger over the chart to read its values.")
                    }
                }
            }

            Block {
                // On the phone what is read comes before what is set.
                place: page.touch ? 2 : 1
                column: Math.min(1, grid.count - 1)

                CardPanel {
                    spacing: 20

                    StageChips {
                        objectName: "vpdStage"
                        Layout.fillWidth: true
                        pad: page.touch ? 24 : 16
                        names: page.chipNames
                        current: light.stageIndex
                        onPicked: index => light.stageIndex = index
                    }

                    RowLayout {
                        visible: acinfinity.status === 2 || climate.followController
                        Layout.fillWidth: true
                        spacing: 8
                        PlainLabel {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: page.live ? qsTr("Live from the AC Infinity controller") : qsTr("Take air values from the AC Infinity controller")
                            color: page.live ? theme.accent : theme.foreground
                        }
                        Switch {
                            focusPolicy: Qt.NoFocus
                            checked: climate.followController
                            onToggled: climate.followController = checked
                        }
                    }

                    // Live values are read, not set: no sliders for them.
                    GridLayout {
                        objectName: "vpdLive"
                        visible: page.live
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 8
                        rowSpacing: 0
                        uniformCellWidths: true
                        PlainLabel { text: qsTr("Air temperature"); color: theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                        PlainLabel { text: qsTr("Humidity"); color: theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                        PlainLabel { text: win.fmt(climate.airTemperature, 1) + " °C"; font.pixelSize: 20; font.weight: Font.Medium; color: theme.accent }
                        PlainLabel { text: win.fmt(climate.humidity, 0) + " %"; font.pixelSize: 20; font.weight: Font.Medium; color: theme.accent }
                    }

                    TargetSlider {
                        visible: !page.live
                        Layout.fillWidth: true
                        objectName: "vpdAir"
                        label: qsTr("Air temperature")
                        valueText: win.fmt(climate.airTemperature, 1) + " °C"
                        showBand: false
                        from: 10; to: 45; stepSize: 0.5
                        value: climate.airTemperature
                        scaleStart: "10"
                        scaleEnd: "45 °C"
                        onMoved: value => page.setAir(value)
                    }

                    TargetSlider {
                        visible: !page.live
                        Layout.fillWidth: true
                        label: qsTr("Humidity")
                        valueText: win.fmt(climate.humidity, 0) + " %"
                        showBand: climate.idealHumidity.length === 2
                        inBand: climate.zone === 3
                        from: 0; to: 100; stepSize: 1
                        value: climate.humidity
                        bandFrom: showBand ? climate.idealHumidity[0] : 0
                        bandTo: showBand ? climate.idealHumidity[1] : 0
                        scaleStart: "0"
                        scaleMiddle: showBand ? qsTr("Ideal %1 %").arg(page.humidityRange(climate.idealHumidity[0], climate.idealHumidity[1])) : ""
                        scaleEnd: "100 %"
                        onMoved: value => page.setHumidity(value)
                    }

                    // Which offset counts; with the controller the lamps say it.
                    StageChips {
                        objectName: "vpdLamps"
                        visible: !page.live && climate.leafOffsetDarkSet
                        Layout.fillWidth: true
                        names: [qsTr("Lamps on"), qsTr("Lamps off")]
                        current: climate.lampsOn ? 0 : 1
                        onPicked: index => climate.lampsOn = index === 0
                    }
                    LeafOffsets { Layout.fillWidth: true }
                }
            }

            Block {
                place: page.touch ? 1 : 2
                column: grid.count - 1

                CardPanel {
                    objectName: "vpdResult"
                    color: Qt.tint(theme.surface, win.tint(theme.accent, 0.12))
                    border.width: 0
                    spacing: 12

                    Heading { text: qsTr("LEAF VPD") }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        PlainLabel {
                            text: win.fmt(climate.leafVpd, 2) + " kPa"
                            font.pixelSize: 32
                            font.weight: Font.Medium
                            color: theme.accent
                        }
                        Item { Layout.fillWidth: true }
                        Rectangle {
                            radius: height / 2
                            color: page.zoneColor(climate.zone)
                            border.width: climate.zone === 0 ? 1 : 0
                            border.color: win.tint(theme.foreground, 0.3)
                            implicitWidth: zoneChip.implicitWidth + 18
                            implicitHeight: zoneChip.implicitHeight + 8
                            PlainLabel {
                                id: zoneChip
                                anchors.centerIn: parent
                                text: page.zoneNames[climate.zone]
                                color: climate.zone === 3 ? theme.accentForeground : theme.foreground
                                font.weight: Font.Medium
                            }
                        }
                    }

                    VpdScale {
                        Layout.fillWidth: true
                        value: climate.leafVpd
                        bands: climate.bands
                        way: climate.toIdeal
                        zoneColor: page.zoneColor
                    }

                    PlainLabel {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: climate.idealHumidity.length === 2
                              ? qsTr("Ideal for %1 at %2 °C: %3 % humidity (%4 kPa).")
                                    .arg(page.stageNames[climate.stage])
                                    .arg(win.fmt(climate.airTemperature, 1))
                                    .arg(page.humidityRange(climate.idealHumidity[0], climate.idealHumidity[1]))
                                    .arg(page.range(climate.bands[0], climate.bands[1], 2))
                              : qsTr("At %1 °C no humidity reaches the ideal range for %2 (%3 kPa). Change the temperature.")
                                    .arg(win.fmt(climate.airTemperature, 1))
                                    .arg(page.stageNames[climate.stage])
                                    .arg(page.range(climate.bands[0], climate.bands[1], 2))
                    }

                    WarningBox { text: climate.leafVpd < 0 ? qsTr("Below zero: the leaves are colder than the air's dew point, so water condenses on them.") : "" }
                    WarningBox {
                        strength: climate.moldRisk === 2 ? 0.15 : 0.08
                        text: climate.leafVpd < 0 || climate.moldRisk === 0 ? ""
                            : climate.moldRisk === 2
                              ? qsTr("Grey mould risk: from 80 % humidity at 10–29 °C, Botrytis can infect, most of all dense buds and damaged tissue.")
                              : qsTr("Flowering above 50 % humidity: extension services advise staying below 50 % against bud rot.")
                    }

                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.tint(theme.foreground, 0.12) }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 3
                        columnSpacing: 8
                        rowSpacing: 0
                        uniformCellWidths: true
                        PlainLabel { text: qsTr("Leaf temperature"); color: theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                        PlainLabel { text: qsTr("Air VPD"); color: theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                        PlainLabel { text: qsTr("Dew point"); color: theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                        PlainLabel { text: win.fmt(climate.airTemperature + climate.leafOffsetNow, 1) + " °C"; font.weight: Font.Medium }
                        PlainLabel { text: win.fmt(climate.airVpd, 2) + " kPa"; font.weight: Font.Medium }
                        PlainLabel { text: isFinite(climate.dewPoint) ? win.fmt(climate.dewPoint, 1) + " °C" : "–"; font.weight: Font.Medium }
                    }

                    PlainLabel {
                        visible: isFinite(climate.dewPoint)
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.muted
                        font.pixelSize: 12
                        text: qsTr("The leaves are %1 °C above the dew point.")
                                  .arg(win.fmt(climate.airTemperature + climate.leafOffsetNow - climate.dewPoint, 1))
                    }
                }
            }

            Block {
                place: 3
                shown: page.sourcesShown

                CardPanel {
                    Sources {
                        objectName: "vpdSources"
                        lines: [
                    qsTr("How strongly the air pulls water out of the leaves, from air temperature, humidity and leaf temperature."),
                    qsTr("Leaves are often a little cooler than the air, under strong light sometimes warmer. Measure them with an infrared thermometer, with the lamps on and off, and enter the differences under “Leaf vs. air”."),
                    qsTr("Formula and bands from the Pulse Grow spreadsheet “VPD Chart Maker and Calculator” (<a href=\"https://pulsegrow.com/blog/vpd\">pulsegrow.com/blog/vpd</a>): saturation pressure 0.61078 · e^(17.2694 · T / (T + 237.3)) kPa, leaf VPD = saturation at leaf temperature − saturation at air temperature × humidity."),
                    qsTr("The spreadsheet's single-value calculator uses 238.3 instead of 237.3 and shows slightly less (about 0.006 kPa at 25 °C, up to 0.09 kPa at 45 °C in dry air); this page follows its chart."),
                    qsTr("The bands per growth stage are Pulse Grow's, a manufacturer of grow-room sensors. No study found tested which VPD is best, but the ideal bands lie where studies grew cannabis (VPD of the air): cuttings 0.6 to 0.7 kPa (<a href=\"https://doi.org/10.1016/j.scienta.2023.112614\">Sae-Tang 2024</a>), growth 0.9 to 1.4 (<a href=\"https://pmc.ncbi.nlm.nih.gov/articles/PMC11190854\">Collado 2024</a>, <a href=\"https://pmc.ncbi.nlm.nih.gov/articles/PMC10857075\">Ahrens 2024</a>, <a href=\"https://pmc.ncbi.nlm.nih.gov/articles/PMC3550580\">Chandra 2011</a>), flowering 1.2 to 1.5, in one study 2.0 by day (<a href=\"https://pmc.ncbi.nlm.nih.gov/articles/PMC7987162\">Westmoreland 2021</a>, <a href=\"https://pmc.ncbi.nlm.nih.gov/articles/PMC8144505\">Rodriguez-Morrison 2021</a>, <a href=\"https://pmc.ncbi.nlm.nih.gov/articles/PMC9551646\">Llewellyn 2022</a>)."),
                    qsTr("Dew point with the same formula (Magnus form), as given by AZMET, University of Arizona (<a href=\"https://azmet.arizona.edu/azmet/dewpoint.html\">azmet.arizona.edu</a>)."),
                    qsTr("Grey mould: University of Kentucky fact sheet PPFS-GEN-19 (<a href=\"https://publications.ca.uky.edu/sites/publications.ca.uky.edu/files/ppfs-gen-19.pdf\">publications.ca.uky.edu</a>): infection from 80 % humidity on wounded tissue, best at 90 %, none above 85 °F (29.4 °C). Oregon State's PNW handbook for hemp (<a href=\"https://pnwhandbooks.org/plantdisease/host-disease/hemp-cannabis-sativa-gray-mold-botrytis-bud-blight-stem-canker\">pnwhandbooks.org</a>) gives 50–80 °F and advises below 50 % in greenhouses, as does Utah State (<a href=\"https://extension.usu.edu/planthealth/ipm/notes_ag/hemp-bud-rot\">extension.usu.edu</a>)."),
                    qsTr("The warning looks at the air only. Leaf wetness and air movement matter as much and are not measured here.")
                        ]
                    }
                }
            }
        }

        Item { implicitHeight: 8 }
    }
}
