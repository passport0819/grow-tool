import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// What is set once: the connections, the stage and the days, the leaf offsets.
Flickable {
    id: page
    contentHeight: column.implicitHeight + 32

    ColumnLayout {
        id: column
        x: 16
        y: 16
        width: page.width - 32
        spacing: 12

        TapHandler { onTapped: win.endTyping() }

        ConnectionsCard {}
        NoticesCard {}
        GrowCard {}
        CardPanel {
            spacing: 8
            LeafOffsets { Layout.fillWidth: true }
            SmallText { text: qsTr("The leaf VPD is worked out with it.") }
        }
        SmallText { text: qsTr("What is set here counts on this phone only; the computer has its own values.") }
        SmallText { text: qsTr("This app only reads: it changes nothing on the controller.") }
        SmallText { text: qsTr("Grow Tool %1").arg(Qt.application.version) }
    }
    ScrollBar.vertical: ScrollBar {}
}
