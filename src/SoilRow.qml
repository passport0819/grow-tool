import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One pot: how moist it is, and whether it wants water.
ColumnLayout {
    id: soilItem
    property string number   // of its channel
    required property TentData source
    readonly property var sensor: win.soilSensor(number)
    readonly property real moisture: sensor && isFinite(sensor.moisture) ? sensor.moisture : NaN
    // Below this it wants water; 0 for no limit.
    readonly property real limit: typeof alerts !== "undefined" && alerts.soilBelow[number] !== undefined ? alerts.soilBelow[number] : 0
    // Not from an old reading: the pot may have had its water since.
    readonly property bool old: sensor !== null && source.isOld(ecowitt.updated)
    readonly property bool dry: !old && limit > 0 && moisture < limit
    Layout.fillWidth: true
    spacing: 4
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        PlainLabel { Layout.fillWidth: true; elide: Text.ElideRight; text: win.soilName(soilItem.number) }
        PlainLabel {
            objectName: "soilDry:" + soilItem.number
            visible: soilItem.dry || soilItem.old || isNaN(soilItem.moisture)
            color: soilItem.old ? theme.muted : theme.warning
            font.weight: Font.DemiBold
            text: soilItem.dry ? qsTr("water now") : soilItem.old ? qsTr("old reading") : qsTr("no reading")
        }
        PlainLabel {
            text: soilItem.source.value(soilItem.moisture, 0, " %")
            font.weight: Font.Medium
            font.pixelSize: 18
            color: soilItem.old ? theme.muted : theme.accent
        }
    }
    PlainLabel {
        objectName: "soilBattery:" + soilItem.number
        visible: soilItem.sensor !== null && soilItem.sensor.batteryState === 1   // EcowittApi::BatteryLow
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        font.pixelSize: 12
        color: theme.warning
        text: qsTr("Sensor battery low")
    }
    Rectangle {
        objectName: "soilBar:" + soilItem.number
        visible: !isNaN(soilItem.moisture)
        Layout.fillWidth: true
        implicitHeight: 6
        radius: 3
        color: win.tint(theme.foreground, 0.1)
        Rectangle {
            width: parent.width * Math.max(0, Math.min(100, soilItem.moisture || 0)) / 100
            height: parent.height
            radius: 3
            color: theme.accent
        }
        // The limit for the notice
        Rectangle {
            visible: soilItem.limit > 0
            x: parent.width * Math.min(100, soilItem.limit) / 100 - 1
            y: -3
            width: 2
            height: 12
            color: theme.foreground
        }
    }
}
