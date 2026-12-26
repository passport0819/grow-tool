import QtQuick
import QtQuick.Controls

// Choices that can be switched on together, wrapping onto more rows. A chosen
// one shows the colour of its line.
Flow {
    id: root
    // [{key, name, color}]
    property var choices: []
    property var chosen: []
    // More for fingers.
    property int pad: 14
    signal toggled(string key)
    spacing: 6

    Repeater {
        model: root.choices
        delegate: Rectangle {
            id: chip
            objectName: "metric:" + modelData.key
            required property var modelData
            readonly property bool selected: root.chosen.indexOf(modelData.key) >= 0
            width: chipRow.implicitWidth + 20
            height: chipLabel.implicitHeight + root.pad
            radius: Math.min(6, theme.radius)
            color: chipMouse.containsMouse ? win.tint(theme.foreground, selected ? 0.14 : 0.08)
                 : win.tint(theme.foreground, selected ? 0.10 : 0.04)
            border.width: activeFocus ? 2 : selected ? 1 : 0
            border.color: activeFocus ? theme.foreground : modelData.color
            function toggle() { root.toggled(modelData.key) }
            activeFocusOnTab: true
            Keys.onSpacePressed: toggle()
            Keys.onReturnPressed: toggle()
            Keys.onEnterPressed: toggle()
            Accessible.role: Accessible.CheckBox
            Accessible.name: modelData.name
            Accessible.checkable: true
            Accessible.checked: selected
            Accessible.focusable: true
            Accessible.onPressAction: toggle()

            Row {
                id: chipRow
                anchors.centerIn: parent
                spacing: 6
                Rectangle {
                    visible: chip.selected
                    anchors.verticalCenter: parent.verticalCenter
                    width: 8
                    height: 8
                    radius: 4
                    color: chip.modelData.color
                }
                PlainLabel {
                    id: chipLabel
                    text: chip.modelData.name
                    color: chip.selected ? theme.foreground : theme.muted
                    font.weight: chip.selected ? Font.DemiBold : Font.Normal
                }
            }
            MouseArea {
                id: chipMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: { win.endTyping(); chip.toggle() }
            }
        }
    }
}
