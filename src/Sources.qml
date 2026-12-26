import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Where a page's values come from: paragraphs that may hold links.
Fold {
    id: root
    property var lines: []
    title: qsTr("Sources and caveats")

    Repeater {
        model: root.open ? root.lines : []
        delegate: SmallText {
            required property string modelData
            linkColor: theme.accent
            textFormat: Text.StyledText
            text: modelData
            onLinkActivated: link => Qt.openUrlExternally(link)
            HoverHandler { cursorShape: parent.hoveredLink !== "" ? Qt.PointingHandCursor : Qt.ArrowCursor }
        }
    }
}
