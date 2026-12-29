import QtQuick
import QtQuick.Layouts

// Where the leaf VPD stands: the stage's bands side by side, a mark at the
// value, and in words how far it is from the ideal band and what would help.
ColumnLayout {
    id: root
    spacing: 4

    property real value
    property var bands   // Climate::bands
    property var way     // Climate::toIdeal
    property var zoneColor

    // A little more than the acceptable band; beyond that the mark stays at the end.
    readonly property real room: (bands[5] - bands[4]) * 0.2
    readonly property real from: Math.max(0, bands[4] - room)
    readonly property real to: bands[5] + room
    function position(v) { return Math.max(0, Math.min(1, (v - from) / (to - from))) }

    readonly property string distance: {
        if (way.off === 0)
            return qsTr("In the ideal range.")
        // Never "0.00 above".
        const far = win.fmt(Math.max(0.01, Math.abs(way.off)), 2)
        if (way.humidity === undefined)   // it is the temperature, not the humidity
            return way.off > 0 ? qsTr("%1 kPa above ideal.").arg(far) : qsTr("%1 kPa below ideal.").arg(far)
        return way.off > 0 ? qsTr("%1 kPa above ideal: too dry.").arg(far) : qsTr("%1 kPa below ideal: too humid.").arg(far)
    }
    readonly property string advice: {
        if (way.humidity === undefined)
            return ""
        if (way.mold)
            return qsTr("Better cooler than more humid, because of mould.")
        const by = win.fmt(Math.abs(way.humidity), 0)
        return way.humidity > 0 ? qsTr("Ideal with the humidity about %1 % higher.").arg(by) : qsTr("Ideal with the humidity about %1 % lower.").arg(by)
    }

    RowLayout {
        Layout.fillWidth: true
        PlainLabel { text: qsTr("too low"); color: theme.muted; font.pixelSize: 11; Layout.fillWidth: true }
        PlainLabel { text: qsTr("too high"); color: theme.muted; font.pixelSize: 11 }
    }

    Item {
        id: track
        objectName: "vpdTrack"
        Layout.fillWidth: true
        implicitHeight: 24

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width
            height: 12
            radius: Math.min(6, theme.radius)
            color: root.zoneColor(0)
            border.width: 1
            border.color: win.tint(theme.foreground, 0.2)
        }
        Repeater {
            model: [1, 2, 3]   // the wider bands lie under the narrower ones
            delegate: Rectangle {
                required property int modelData
                readonly property real low: root.position(root.bands[6 - 2 * modelData])
                readonly property real high: root.position(root.bands[7 - 2 * modelData])
                objectName: modelData === 3 ? "vpdIdeal" : ""
                anchors.verticalCenter: parent.verticalCenter
                x: low * track.width
                width: (high - low) * track.width
                height: 12
                // Opaque, or the bands below would shine through.
                color: Qt.tint(theme.surface, root.zoneColor(modelData))
            }
        }
        Rectangle {
            objectName: "vpdMark"
            x: root.position(root.value) * track.width - width / 2
            width: 6
            height: parent.height
            radius: 3
            color: theme.foreground
            border.width: 1
            border.color: theme.surface
        }
    }

    // What the ideal band spans, under it.
    Item {
        Layout.fillWidth: true
        implicitHeight: span.implicitHeight
        PlainLabel {
            id: span
            x: Math.max(0, Math.min(parent.width - width, (root.position(root.bands[0]) + root.position(root.bands[1])) / 2 * parent.width - width / 2))
            text: qsTr("ideal %1").arg(win.fmt(root.bands[0], 1) + "–" + win.fmt(root.bands[1], 1))
            color: theme.muted
            font.pixelSize: 11
        }
    }

    PlainLabel {
        objectName: "vpdWay"
        Layout.fillWidth: true
        Layout.topMargin: 4
        wrapMode: Text.Wrap
        font.weight: Font.Medium
        text: root.advice === "" ? root.distance : root.distance + "\n" + root.advice
    }
}
