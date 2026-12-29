import QtQuick
import QtQuick.Layouts

// How much warmer or colder the leaves are than the air, with the lamps on and
// off. The second follows the first until it is entered, and again when emptied.
ColumnLayout {
    id: root
    spacing: 4

    NumberField {
        objectName: "leafOffset"
        Layout.fillWidth: true
        label: qsTr("Leaf vs. air, lamps on")
        unit: "°C"
        unitWidth: 24
        decimals: 1
        value: climate.leafOffset
        onEdited: value => climate.leafOffset = Math.max(-10, Math.min(10, value))
    }
    NumberField {
        objectName: "leafOffsetDark"
        Layout.fillWidth: true
        label: qsTr("Leaf vs. air, lamps off")
        unit: "°C"
        unitWidth: 24
        decimals: 1
        optional: true
        value: climate.leafOffsetDark
        onEdited: value => climate.leafOffsetDark = Math.max(-10, Math.min(10, value))
    }
    SmallText {
        objectName: "leafOffsetHint"
        text: climate.leafOffsetDarkSet ? qsTr("Empty the second field and the value for lamps on counts for both.")
            : qsTr("With the lamps off the same value counts until you enter one. In the dark leaves are usually closer to the air temperature.")
    }
}
