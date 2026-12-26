import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A row of equal-width choices, the chosen one filled with the accent colour.
RowLayout {
    id: root
    property var names: []
    property int current: -1
    // More for fingers.
    property int pad: 16
    signal picked(int index)
    spacing: 6

    Repeater {
        model: root.names
        delegate: Rectangle {
            id: segment
            required property int index
            required property string modelData
            readonly property bool selected: root.current === index
            function pick() { root.picked(segment.index) }
            activeFocusOnTab: root.enabled
            Keys.onSpacePressed: pick()
            Keys.onReturnPressed: pick()
            Keys.onEnterPressed: pick()
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData
            Accessible.checkable: true
            Accessible.checked: selected
            Accessible.focusable: true
            Accessible.onPressAction: pick()
            border.width: activeFocus ? 2 : 0
            border.color: theme.foreground
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            implicitHeight: segmentLabel.implicitHeight + root.pad
            radius: Math.min(6, theme.radius)
            opacity: root.enabled ? 1 : 0.5
            color: selected ? theme.accent
                 : segmentMouse.containsMouse ? win.tint(theme.foreground, 0.08)
                 : win.tint(theme.foreground, 0.04)
            PlainLabel {
                id: segmentLabel
                anchors.centerIn: parent
                width: parent.width - 8
                horizontalAlignment: Text.AlignHCenter
                // Rather a little smaller than cut off.
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 11
                elide: Text.ElideRight
                text: segment.modelData
                color: segment.selected ? theme.accentForeground : theme.foreground
                font.weight: segment.selected ? Font.DemiBold : Font.Normal
            }
            MouseArea {
                id: segmentMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: { win.endTyping(); segment.pick() }
            }
        }
    }
}
