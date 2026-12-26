import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The readings over time. How far back stays at the top while the rest scrolls.
ColumnLayout {
    id: page
    required property TentData source
    spacing: 0

    StageChips {
        objectName: "phoneSpan"
        Layout.fillWidth: true
        Layout.margins: 16
        Layout.bottomMargin: 12
        pad: 24
        // Short, so that all four fit a narrow phone.
        names: [qsTr("24 h"), qsTr("7 days"), qsTr("30 days"), qsTr("Grow")]
        current: page.source.spans.indexOf(page.source.hours)
        onPicked: index => page.source.hours = page.source.spans[index]
    }

    Flickable {
        objectName: "historyFlick"
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        contentHeight: panel.implicitHeight + (soilNote.visible ? soilNote.height + 12 : 0) + 16

        HistoryPanel {
            id: panel
            objectName: "historyPanel"
            x: 16
            width: parent.width - 32
            source: page.source
            touch: true
            spansShown: false
            plotHeight: page.source.metricGroups.length > 1 ? 180 : 280
        }
        // The cloud fills the tent's air and the levels in, nobody the rest.
        SmallText {
            id: soilNote
            objectName: "soilNote"
            visible: page.source.metrics.some(m => m.startsWith("soil:") || m.startsWith("room"))
            x: 16
            y: panel.implicitHeight + 12
            width: parent.width - 32
            text: qsTr("Soil and room are only kept while this app is open in the home network.")
        }
        ScrollBar.vertical: ScrollBar {}
    }
}
