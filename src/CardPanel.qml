import QtQuick
import QtQuick.Layouts

// A rounded card on the theme's surface colour; children go in a column.
Rectangle {
    id: root
    default property alias content: column.data
    property alias spacing: column.spacing
    property int padding: 16

    Layout.fillWidth: true
    implicitHeight: column.implicitHeight + 2 * padding
    radius: theme.radius
    color: theme.surface
    border.width: 1
    border.color: win.tint(theme.foreground, 0.1)

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: root.padding
        spacing: 16
    }
}
