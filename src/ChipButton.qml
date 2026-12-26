import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A quiet button that still looks like one, as low as the choices beside it.
Button {
    id: root
    focusPolicy: Qt.TabFocus
    topInset: 0
    bottomInset: 0
    topPadding: 6
    bottomPadding: 6
    leftPadding: 12
    rightPadding: 12
    implicitHeight: 32
    background: Rectangle {
        radius: Math.min(6, theme.radius)
        color: win.tint(theme.foreground, root.down ? 0.2 : root.hovered && root.enabled ? 0.14 : 0.07)
        border.width: root.visualFocus ? 2 : 0
        border.color: theme.foreground
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
