import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A warning on tinted ground; without a text it takes no room.
Rectangle {
    property alias text: label.text
    property real strength: 0.15
    visible: text !== ""
    Layout.fillWidth: true
    implicitHeight: label.implicitHeight + 20
    radius: Math.min(4, theme.radius)
    color: win.tint(theme.warning, strength)
    PlainLabel {
        id: label
        anchors.fill: parent
        anchors.margins: 10
        color: theme.warning
        wrapMode: Text.Wrap
    }
}
