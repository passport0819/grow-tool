import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A part that stays folded away until its header is clicked. What it holds is
// only hidden, so nothing typed or chosen in it is lost.
ColumnLayout {
    id: root
    property string title
    // What stands in it, in short, shown while it is closed.
    property string summary: ""
    property bool open: false
    // Less in the eye, for a mere explanation.
    property bool small: false
    default property alias content: inner.data
    Layout.fillWidth: true
    spacing: 6

    Rectangle {
        id: header
        objectName: root.objectName + "Header"
        function toggle() { root.open = !root.open }
        Layout.fillWidth: true
        implicitHeight: titleLabel.implicitHeight + 12
        radius: Math.min(4, theme.radius)
        color: mouse.containsMouse ? win.tint(theme.foreground, 0.06) : "transparent"
        border.width: activeFocus ? 2 : 0
        border.color: theme.foreground
        activeFocusOnTab: true
        Keys.onSpacePressed: toggle()
        Keys.onReturnPressed: toggle()
        Keys.onEnterPressed: toggle()
        Accessible.role: Accessible.Button
        Accessible.name: root.title
        Accessible.focusable: true
        Accessible.onPressAction: toggle()

        RowLayout {
            anchors.fill: parent
            spacing: 6
            // Drawn, as Android's fonts have no such sign.
            Canvas {
                id: arrow
                readonly property color ink: theme.muted
                readonly property bool open: root.open
                Layout.preferredWidth: 12
                Layout.preferredHeight: 12
                onInkChanged: requestPaint()
                onOpenChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    ctx.fillStyle = ink
                    ctx.beginPath()
                    for (const [x, y] of open ? [[1, 4], [9, 4], [5, 9]] : [[2, 2], [2, 10], [7, 6]])
                        ctx.lineTo(x, y)
                    ctx.closePath()
                    ctx.fill()
                }
            }
            PlainLabel {
                id: titleLabel
                Layout.fillWidth: !summaryLabel.visible
                elide: Text.ElideRight
                font.pixelSize: root.small ? 12 : 14
                color: root.small ? theme.muted : theme.foreground
                text: root.title
            }
            PlainLabel {
                id: summaryLabel
                visible: !root.open && root.summary !== ""
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideRight
                color: theme.muted
                font.pixelSize: 12
                text: root.summary
            }
        }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: { win.endTyping(); header.toggle() }
        }
    }
    ColumnLayout {
        id: inner
        visible: root.open
        Layout.fillWidth: true
        spacing: 8
    }
}
