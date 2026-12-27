import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The stage, and the days the grow and the flowering began on.
CardPanel {
    spacing: 12

    Heading { text: qsTr("THIS GROW") }
    WarningBox { text: climate.saveError }
    WarningBox { text: light.saveError }
    StageChips {
        objectName: "tentStage"
        Layout.fillWidth: true
        names: [qsTr("Seedling"), qsTr("Cuttings"), qsTr("Vegetative"), qsTr("Flowering")]
        current: light.stageIndex
        onPicked: index => light.stageIndex = index
    }
    SmallText { text: qsTr("One stage for VPD, light and all warnings.") }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        PlainLabel {
            objectName: "growDay"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            // history.count: a new day shows with its first reading.
            readonly property int day: { history.count; climate.growStart; return climate.growDay() }
            text: day > 0 ? qsTr("Day %1 of the grow, which began on").arg(day) : qsTr("The grow began on")
        }
        DateField {
            objectName: "growStart"
            Accessible.name: qsTr("The grow began on")
            date: climate.growStart
            onEdited: date => climate.growStart = date
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        PlainLabel {
            objectName: "bloomDay"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            readonly property int day: { history.count; climate.bloomStart; return climate.bloomDay() }
            text: day > 0 ? qsTr("Day %1 of flowering (week %2), which began on").arg(day).arg(Math.ceil(day / 7))
                          : qsTr("Flowering began on")
        }
        DateField {
            objectName: "bloomStart"
            Accessible.name: qsTr("Flowering began on")
            date: climate.bloomStart
            onEdited: date => climate.bloomStart = date
        }
    }
    // The lamps tell since when the nights are long.
    RowLayout {
        id: bloomGuess
        objectName: "bloomGuess"
        readonly property string date: { history.dayCount; return climate.bloomStart === "" ? climate.shortDaysSince(history) : "" }
        Layout.fillWidth: true
        visible: date !== ""
        spacing: 8
        PlainLabel {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.muted
            text: qsTr("By the lamp hours, flowering began on %1.").arg(win.dayText(bloomGuess.date))
        }
        Button {
            objectName: "bloomGuessTake"
            text: qsTr("Use this day")
            onClicked: { climate.bloomStart = bloomGuess.date; climate.stage = 2 }
        }
    }
}
