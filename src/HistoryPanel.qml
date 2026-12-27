import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The readings over time: which lines, how far back, a chart for each unit,
// and what it was like with the lamps on and off.
ColumnLayout {
    id: root
    required property TentData source
    // For fingers: see HistoryChart. A page with room of its own for the spans
    // and larger charts says so.
    property bool touch: false
    property bool spansShown: true
    property real plotHeight: root.source.metricGroups.length > 1 ? 140 : 180
    property real hoverTime: NaN
    property alias figuresOpen: figures.open
    Layout.fillWidth: true
    spacing: 10

    MetricChips {
        Layout.fillWidth: true
        pad: root.touch ? 24 : 14
        choices: root.source.metricChoices
        chosen: root.source.metrics
        onToggled: key => root.source.toggleMetric(key)
    }

    StageChips {
        Layout.fillWidth: true
        objectName: "historySpan"
        visible: root.spansShown
        names: root.source.spanNames
        current: root.source.spans.indexOf(root.source.hours)
        onPicked: index => root.source.hours = root.source.spans[index]
    }

    Repeater {
        model: root.source.metricGroups
        delegate: HistoryChart {
            required property var modelData
            objectName: "historyChart"
            Layout.fillWidth: true
            Layout.topMargin: 6
            hours: root.source.shownHours
            daily: root.source.wholeGrow
            unit: modelData.unit
            decimals: modelData.decimals
            meanDecimals: modelData.fan ? 1 : modelData.decimals
            fixedLow: modelData.fan || modelData.light ? 0 : NaN
            fixedHigh: modelData.fan ? 10 : NaN
            stepped: !root.source.wholeGrow && (modelData.fan || modelData.light)
            plotHeight: root.plotHeight
            touch: root.touch
            hoverTime: root.hoverTime
            onHoverRequested: time => root.hoverTime = time
            series: {
                history.count
                history.dayCount
                root.source.slot   // up to now, also when nothing new comes in
                light.levelPercents   // the light line follows the level table
                return modelData.keys.map((choice, i) => ({
                    key: choice.key, name: choice.name, color: choice.color, dash: i % 4,
                    points: root.source.pointsOf(choice.key), stats: root.source.statsOf(choice.key)
                }))
            }
        }
    }

    // Low, average and high with the lamps on and off, and how much of
    // the time the air was where it should be.
    Fold {
        id: figures
        objectName: "dayNightFold"
        visible: root.source.dayNight.all !== undefined && root.source.dayNight.all.temperature !== undefined
        title: qsTr("Lamps on and off")
        summary: {
            const share = part => part === undefined || part.vpdIn === undefined ? "–" : win.fmt(part.vpdIn * 100, 0) + " %"
            return qsTr("VPD in range: %1, %2").arg(share(root.source.dayNight.on)).arg(share(root.source.dayNight.off))
        }

        GridLayout {
            id: dayNightTable
            objectName: "dayNight"
            Layout.fillWidth: true
            columns: 3
            columnSpacing: 8
            rowSpacing: 4
            readonly property var cells: {
                translator.language
                const on = root.source.dayNight.on || {}, off = root.source.dayNight.off || {}
                const span = (v, decimals) => v === undefined ? "–"
                    : win.fmt(v.min, decimals) + " · " + win.fmt(v.mean, decimals) + " · " + win.fmt(v.max, decimals)
                const share = v => v === undefined ? "–" : win.fmt(v * 100, 0) + " %"
                return [
                    ["", qsTr("Lamps on"), qsTr("Lamps off")],
                    [qsTr("Temp.") + " °C", span(on.temperature, 1), span(off.temperature, 1)],
                    [qsTr("Hum.") + " %", span(on.humidity, 0), span(off.humidity, 0)],
                    [qsTr("Leaf VPD") + " kPa", span(on.vpd, 2), span(off.vpd, 2)],
                    [qsTr("Temp. in range"), share(on.temperatureIn), share(off.temperatureIn)],
                    [qsTr("VPD in range"), share(on.vpdIn), share(off.vpdIn)]
                ]
            }
            Repeater {
                model: dayNightTable.cells.length * 3
                delegate: PlainLabel {
                    required property int index
                    readonly property int row: Math.floor(index / 3)
                    Layout.fillWidth: index % 3 > 0
                    Layout.preferredWidth: index % 3 > 0 ? 1 : -1
                    horizontalAlignment: index % 3 > 0 ? Text.AlignRight : Text.AlignLeft
                    elide: Text.ElideRight
                    font.pixelSize: 12
                    color: row === 0 || index % 3 === 0 ? theme.muted : theme.foreground
                    text: dayNightTable.cells[row][index % 3]
                }
            }
        }
        PlainLabel {
            visible: dayNightTable.visible
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.muted
            font.pixelSize: 12
            text: root.source.wholeGrow
                  ? qsTr("Low · average · high. In range: share of the time in the temperature range, and in the good or ideal VPD band, of the stage set on each day; days from before this was kept do not count.")
                  : qsTr("Low · average · high. In range: share of the time in the temperature range, and in the good or ideal VPD band, for %1.").arg(root.source.lightStageName)
        }
    }
}
