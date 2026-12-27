import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A device on the controller, or both lamps: what it runs at, of ten. A tap
// opens its history.
Item {
    id: root
    property string name
    property string note: ""
    property bool off: false          // the note is a warning
    property bool there: true
    property int level: 0
    property string levelText: String(level)
    signal opened()

    Layout.fillWidth: true
    implicitHeight: Math.max(48, words.implicitHeight + 12)
    Accessible.role: Accessible.Button
    Accessible.name: name + " " + (there ? levelText : qsTr("not connected"))
    Accessible.onPressAction: opened()

    RowLayout {
        anchors.fill: parent
        spacing: 12
        ColumnLayout {
            id: words
            Layout.fillWidth: true
            spacing: 2
            PlainLabel { Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 15; text: root.name }
            PlainLabel {
                Layout.fillWidth: true
                visible: root.note !== ""
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: root.off ? theme.warning : theme.muted
                text: root.note
            }
        }
        Row {
            visible: root.there
            spacing: 2
            Repeater {
                model: 10
                delegate: Rectangle {
                    required property int index
                    width: 7
                    height: 14
                    radius: 2
                    color: index < root.level ? theme.accent : win.tint(theme.foreground, 0.1)
                }
            }
        }
        PlainLabel {
            Layout.preferredWidth: root.there ? 44 : -1
            horizontalAlignment: Text.AlignRight
            font.pixelSize: root.there ? 20 : 12
            font.weight: root.there ? Font.Medium : Font.Normal
            color: root.there ? theme.foreground : theme.muted
            text: root.there ? root.levelText : qsTr("not connected")
        }
    }
    TapHandler { onTapped: root.opened() }
}
