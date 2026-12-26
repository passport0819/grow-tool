import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The strains in the tent with how long each flowers by its breeder, and when
// each is ripe: the breeder's window, and the days after it in which it often
// comes instead.
ColumnLayout {
    id: root
    spacing: 8

    readonly property int perUnit: climate.bloomInWeeks ? 7 : 1
    function length(days) { return days > 0 ? days / perUnit : NaN }
    function inDays(length) { return isNaN(length) ? 0 : Math.round(length * perUnit) }

    RowLayout {
        Layout.fillWidth: true
        visible: climate.strains.length > 0
        spacing: 8
        PlainLabel { text: qsTr("Length of flowering in"); Layout.fillWidth: true; wrapMode: Text.Wrap }
        StageChips {
            objectName: "bloomUnit"
            Layout.fillWidth: false
            Layout.preferredWidth: 180
            names: [qsTr("Days"), qsTr("Weeks")]
            current: climate.bloomInWeeks ? 1 : 0
            onPicked: index => climate.bloomInWeeks = index === 1
        }
    }

    Repeater {
        // By number: the field in use stays while its strain changes.
        model: climate.strains.length
        delegate: ColumnLayout {
            id: row
            required property int index
            // Gone for a moment while the last one is removed.
            readonly property var strain: climate.strains[index] ?? { name: "", minDays: 0, maxDays: 0, from: "", to: "", late: "" }
            Layout.fillWidth: true
            Layout.topMargin: 4
            spacing: 6

            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                TextField {
                    id: nameField
                    objectName: "strainName:" + row.index
                    Layout.fillWidth: true
                    placeholderText: qsTr("Name of the strain")
                    Accessible.name: qsTr("Name of the strain")
                    selectByMouse: true
                    topPadding: 6
                    bottomPadding: 6
                    Material.containerStyle: Material.Outlined
                    onEditingFinished: climate.renameStrain(row.index, text)
                    Keys.onReturnPressed: win.endTyping()
                    Keys.onEnterPressed: win.endTyping()
                    Keys.onEscapePressed: { text = row.strain.name; win.endTyping() }
                    Binding on text {
                        when: !nameField.activeFocus
                        value: row.strain.name
                        restoreMode: Binding.RestoreNone
                    }
                }
                ChipButton {
                    objectName: "strainRemove:" + row.index
                    text: qsTr("Remove")
                    Accessible.name: qsTr("Remove %1").arg(nameField.text)
                    onClicked: { win.endTyping(); climate.removeStrain(row.index) }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                NumberField {
                    objectName: "bloomMin:" + row.index
                    Layout.fillWidth: true
                    label: qsTr("Flowers for")
                    accessibleName: qsTr("At least")
                    unit: qsTr("to")
                    unitWidth: 18
                    decimals: 1
                    minimum: 0
                    optional: true
                    value: root.length(row.strain.minDays)
                    onEdited: value => climate.setStrainDays(row.index, root.inDays(value), row.strain.maxDays)
                }
                NumberField {
                    objectName: "bloomMax:" + row.index
                    Layout.fillWidth: false
                    accessibleName: qsTr("At most")
                    unit: climate.bloomInWeeks ? qsTr("weeks") : qsTr("days")
                    decimals: 1
                    minimum: 0
                    optional: true
                    value: root.length(row.strain.maxDays)
                    onEdited: value => climate.setStrainDays(row.index, row.strain.minDays, root.inDays(value))
                }
            }
            PlainLabel {
                objectName: "harvestWindow:" + row.index
                Layout.fillWidth: true
                visible: row.strain.from !== ""
                wrapMode: Text.Wrap
                font.weight: Font.Medium
                color: theme.accent
                readonly property int first: { history.count; return win.daysUntil(row.strain.from) }
                readonly property int last: { history.count; return win.daysUntil(row.strain.to) }
                readonly property string span: row.strain.from === row.strain.to ? win.dayText(row.strain.from)
                    : qsTr("%1 to %2").arg(win.dayText(row.strain.from)).arg(win.dayText(row.strain.to))
                text: first > 1 ? qsTr("Harvest window: %1, in %2 days").arg(span).arg(first)
                    : first === 1 ? qsTr("Harvest window: %1, from tomorrow").arg(span)
                    : last >= 0 ? qsTr("Harvest window: %1, open now").arg(span)
                                : qsTr("Harvest window: %1, past").arg(span)
            }
            PlainLabel {
                objectName: "harvestLate:" + row.index
                Layout.fillWidth: true
                visible: row.strain.late !== ""
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: theme.muted
                text: qsTr("Often later than the breeder says: look until %1.").arg(win.dayText(row.strain.late))
            }
        }
    }

    ChipButton {
        objectName: "strainAdd"
        Layout.topMargin: 6
        text: qsTr("Add a strain")
        onClicked: { win.endTyping(); climate.addStrain() }
    }
}
