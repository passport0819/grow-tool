import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The work around the change to 12 hours on the time axis of the curves:
// defoliating as a span of days, top-dressing as one day. Each is dragged to
// another day, or moved with the arrow keys.
Item {
    id: root
    property int viewFrom: 0
    property int viewTo: 100
    property color color: theme.accent
    property var nameOf: key => key
    // As in PlanChart, so that the days line up.
    readonly property int axisLeft: 40
    readonly property real perDay: (width - axisLeft - 6) / Math.max(1, viewTo - viewFrom)
    readonly property var entries: { plan.revision; return plan.care() }
    function xFor(day) { return axisLeft + (day - viewFrom) * perDay }

    implicitHeight: 48

    Rectangle {
        visible: plan.todayAt >= root.viewFrom && plan.todayAt < root.viewTo
        x: root.xFor(plan.todayAt)
        width: 1
        height: parent.height
        color: win.tint(theme.foreground, 0.5)
    }
    Rectangle {
        visible: plan.bloomAt > root.viewFrom && plan.bloomAt < root.viewTo
        x: root.xFor(plan.bloomAt)
        width: 1
        height: parent.height
        color: win.tint(theme.foreground, 0.3)
    }

    Repeater {
        // By number: the item under the pointer stays while its day changes.
        model: root.entries.length
        delegate: Item {
            id: entry
            required property int index
            readonly property var care: root.entries[index]
            readonly property bool done: care.done !== ""
            objectName: "care:" + care.key
            visible: care.x >= root.viewFrom && care.x < root.viewTo
            x: root.xFor(care.x - care.span)
            y: care.span > 0 ? 2 : 26
            width: Math.max(12, (2 * care.span + 1) * root.perDay)
            height: 20
            activeFocusOnTab: visible
            Accessible.role: Accessible.Slider
            Accessible.name: root.nameOf(care.key)
            Accessible.focusable: true
            function shift(days) { plan.remember(care.key); plan.moveCare(care.key, care.x + days) }
            Keys.onLeftPressed: shift(-1)
            Keys.onRightPressed: shift(1)

            Rectangle {
                anchors.fill: parent
                radius: Math.min(4, theme.radius)
                color: win.tint(root.color, entry.done ? 0.2 : careMouse.containsMouse || careMouse.pressed ? 0.9 : 0.65)
                border.width: entry.activeFocus ? 2 : 0
                border.color: theme.foreground
            }
            PlainLabel {
                // Beside the bar, on the side with room.
                readonly property bool onLeft: entry.x + entry.width + 5 + width > root.width
                x: onLeft ? -width - 5 : entry.width + 5
                anchors.verticalCenter: parent.verticalCenter
                font.pixelSize: 11
                font.strikeout: entry.done
                color: entry.done ? theme.muted : theme.foreground
                text: (entry.care.span > 0 ? qsTr("Defoliate") : qsTr("Top-dress"))
                    + (careMouse.pressed ? " " + Number(entry.care.date.slice(8)) + "." + Number(entry.care.date.slice(5, 7)) + "." : "")
            }
            MouseArea {
                id: careMouse
                anchors.fill: parent
                anchors.margins: -3
                hoverEnabled: true
                preventStealing: true
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                property real from
                property int day
                property bool moved: false
                onPressed: mouse => {
                    win.endTyping()
                    entry.forceActiveFocus()
                    from = mapToItem(root, mouse.x, 0).x
                    day = entry.care.x
                    moved = false
                }
                onPositionChanged: mouse => {
                    if (!pressed)
                        return
                    // Against the lane, as the bar moves under the pointer.
                    const by = mapToItem(root, mouse.x, 0).x - from
                    if (!moved && Math.abs(by) < 4)
                        return
                    if (!moved)
                        plan.remember(entry.care.key)
                    moved = true
                    plan.moveCare(entry.care.key, day + Math.round(by / root.perDay))
                }
            }
        }
    }
}
