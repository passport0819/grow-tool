import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One piece of work on the plants, to tick when it is done.
RowLayout {
    id: root
    // An entry of Plan::care, its name and when it is due.
    property var care
    property string name
    property string when
    // Before the object names, where the same work is shown twice.
    property string prefix: ""
    spacing: 4

    CheckBox {
        objectName: root.prefix + "careDone:" + root.care.key
        padding: 0
        focusPolicy: Qt.TabFocus
        Accessible.name: root.name
        checked: root.care.done !== ""
        onToggled: {
            plan.setCareDone(root.care.key, checked)
            // A click ends the binding; it goes on with the plan.
            checked = Qt.binding(() => root.care.done !== "")
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 0
        PlainLabel {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: root.name
        }
        PlainLabel {
            objectName: root.prefix + "careWhen:" + root.care.key
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pixelSize: 12
            color: theme.muted
            text: root.when
        }
    }
}
