import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The tent now, on one screen: the air, the lamps and the fan, the pots.
// Pulled down it asks anew.
Flickable {
    id: page
    objectName: "phoneNow"
    required property TentData source
    contentHeight: column.implicitHeight + 32
    onDragEnded: if (contentY < -72) source.refreshAll()

    // Readings older than ten minutes are said to be.
    readonly property bool old: source.isOld(acinfinity.updated)
    readonly property var air: source.controller
    // Whether the lamps run, for the range that counts; -1 when not known.
    readonly property int lit: source.lamps.known ? (source.lamps.on ? 1 : 0) : -1
    readonly property var range: { climate.stage; return climate.temperatureRange(lit) }
    function lineOf(key) { history.count; return source.recent(key) }
    function colorOf(key) { const c = source.metricChoices.find(c => c.key === key); return c ? c.color : theme.accent }

    ColumnLayout {
        id: column
        x: 16
        y: 16
        width: page.width - 32
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            PlainLabel {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 17
                font.weight: Font.DemiBold
                text: page.source.growText !== "" ? page.source.growText : qsTr("Grow Tool")
            }
            PlainLabel {
                objectName: "asOf"
                visible: page.air !== null
                font.pixelSize: 12
                color: page.old || (page.air && !page.air.online) ? theme.warning : theme.muted
                text: page.air && !page.air.online ? qsTr("Controller offline") : page.source.age(acinfinity.updated)
            }
        }

        // What needs a look; nothing of it shows while all is well.
        CardPanel {
            visible: page.source.lost
            padding: 14
            spacing: 10
            PlainLabel { Layout.fillWidth: true; wrapMode: Text.Wrap; text: page.source.lostText }
            ChipButton {
                objectName: "openConnections"
                visible: acinfinity.status !== 1
                implicitHeight: 44
                text: qsTr("Open the connections")
                onClicked: win.showSetup("connections")
            }
        }
        WarningBox { text: page.source.lightOff ? page.source.lightOffText + "\n" + page.source.lightOffDetail : "" }
        WarningBox { text: page.source.lightDropText }
        WarningBox { text: history.error }

        CardPanel {
            visible: page.air !== null
            padding: 14
            spacing: 0
            PhoneReading {
                name: qsTr("Temperature")
                number: page.source.value(page.air ? page.air.temperature : NaN, 1, "")
                unit: "°C"
                note: page.range.length > 1 ? qsTr("target %1").arg(win.fmt(page.range[0], 0) + "–" + win.fmt(page.range[1], 0)) : ""
                off: page.air !== null && (climate.stage, climate.temperatureAlarm(page.air.temperature, page.lit) > 0)
                points: page.lineOf("temperature")
                lineColor: page.colorOf("temperature")
                onOpened: win.openHistory(["temperature"])
            }
            PhoneReading {
                name: qsTr("Humidity")
                number: page.source.value(page.air ? page.air.humidity : NaN, 0, "")
                unit: "%"
                points: page.lineOf("humidity")
                lineColor: page.colorOf("humidity")
                onOpened: win.openHistory(["humidity"])
            }
            PhoneReading {
                name: qsTr("Leaf VPD")
                number: page.source.value(page.source.leafVpd, 2, "")
                unit: "kPa"
                note: page.source.airZoneName
                off: page.source.airZone === 0
                points: page.lineOf("vpd")
                lineColor: page.colorOf("vpd")
                onOpened: win.openHistory(["vpd"])
            }
        }

        CardPanel {
            visible: page.source.portNumbers !== ""
            padding: 14
            spacing: 4
            Heading { text: qsTr("LAMPS AND DEVICES") }
            PhoneDevice {
                objectName: "device:lamps"
                readonly property var levels: page.source.lamps.known ? page.source.lamps.levels : [0, 0]
                visible: page.source.lamps.known
                name: qsTr("Lamps")
                note: page.source.lamps.on ? qsTr("about %1 µmol/m²/s").arg(win.fmt(page.source.lamps.ppfd, 0)) : qsTr("off")
                level: Math.max(levels[0], levels[1])
                levelText: levels[0] === levels[1] ? String(levels[0]) : levels[0] + " / " + levels[1]
                onOpened: win.openHistory(["light"])
            }
            Repeater {
                model: page.source.portNumbers === "" ? [] : page.source.portNumbers.split(",")
                delegate: PhoneDevice {
                    required property string modelData   // the port's number
                    readonly property var port: (page.air ? page.air.ports.find(p => String(p.port) === modelData) : undefined)
                        ?? {port: Number(modelData), name: "", online: false, speed: 0, automation: false, automations: []}
                    readonly property var running: port.automation ? port.automations.find(a => a.running) : undefined
                    objectName: "device:" + modelData
                    // The lamps have their own row, once both answer.
                    visible: !page.source.lamps.known || port.port > 2
                    name: page.source.portName(port.port)
                    there: port.online
                    level: port.speed
                    off: port.online && port.automation && page.air.automationsKnown && port.automations.length === 0
                    note: off ? qsTr("No automation group for this port is switched on.")
                        : port.online && running ? page.source.automationText(running) : ""
                    onOpened: win.openHistory(["fan:" + modelData])
                }
            }
        }

        CardPanel {
            objectName: "soilCard"
            visible: win.soilNumbers !== "" || ecowitt.status === 3
            padding: 14
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                Heading { text: qsTr("SOIL MOISTURE") }
                PlainLabel { text: page.source.age(ecowitt.updated); color: page.source.isOld(ecowitt.updated) ? theme.warning : theme.muted; font.pixelSize: 12 }
            }
            SmallText {
                visible: ecowitt.status === 3
                text: qsTr("The soil sensors answer in the home network only.")
            }
            Repeater {
                model: win.soilNumbers === "" || (ecowitt.status === 3 && ecowitt.channels.length === 0) ? [] : win.soilNumbers.split(",")
                delegate: SoilRow {
                    required property string modelData   // the channel's number
                    number: modelData
                    source: page.source
                    TapHandler { onTapped: win.openHistory(["soil:" + modelData]) }
                }
            }
        }
    }
    ScrollBar.vertical: ScrollBar {}
}
