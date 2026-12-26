import QtQuick
import QtQuick.Controls

// A slider for a wish that may only be met roughly. The handle rests on what
// comes out, a mark stays on the wish, and the stretch between them is drawn.
// While dragging, the handle follows the wish.
Slider {
    id: root
    property real wish
    property real shown: wish
    readonly property bool differs: !pressed && Math.abs(shown - wish) > 1e-6
    signal picked(real value)

    snapMode: Slider.SnapAlways
    value: pressed ? wish : shown
    // Keys belong to the window's shortcuts, which work without clicking first.
    focusPolicy: Qt.NoFocus
    onPressedChanged: if (pressed) win.endTyping()
    onMoved: picked(Math.round(value / stepSize) * stepSize)

    function place(v) {
        const share = Math.max(0, Math.min(1, (v - from) / (to - from)))
        return leftPadding + handle.width / 2 + share * (availableWidth - handle.width)
    }

    Rectangle {
        visible: root.differs
        x: Math.min(root.place(root.wish), root.place(root.shown))
        width: Math.abs(root.place(root.wish) - root.place(root.shown))
        height: 6
        anchors.verticalCenter: parent.verticalCenter
        color: theme.warning
    }
    Rectangle {
        objectName: "wishMark"
        visible: root.differs
        z: 1
        x: root.place(root.wish) - width / 2
        width: 2
        height: 28
        anchors.verticalCenter: parent.verticalCenter
        color: theme.foreground
    }
}
