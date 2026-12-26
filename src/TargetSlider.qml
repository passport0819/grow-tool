import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A target slider with the guide band drawn on a thin track under it, so the
// band is visible without hiding the slider's own position.
ColumnLayout {
    id: root
    spacing: 4

    property string label
    property string valueText
    property bool inBand: false
    property string bandText: qsTr("in guide range")
    property real from
    property real to
    property real stepSize
    property real value
    // What comes out of the chosen value, where the two can differ.
    property real shown: value
    property real bandFrom
    property real bandTo
    property real tickAt: NaN
    property bool showBand: true
    property string scaleStart
    property string scaleMiddle
    property string scaleEnd
    signal moved(real value)

    function position(v) {
        return Math.max(0, Math.min(1, (v - from) / (to - from)))
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        PlainLabel { text: root.label; font.weight: Font.Medium; Layout.fillWidth: true; elide: Text.ElideRight }
        Rectangle {
            visible: root.inBand
            radius: height / 2
            color: win.tint(theme.accent, 0.18)
            implicitWidth: chip.implicitWidth + 14
            implicitHeight: chip.implicitHeight + 4
            PlainLabel { id: chip; anchors.centerIn: parent; text: root.bandText; color: theme.accent; font.pixelSize: 11 }
        }
        PlainLabel {
            text: root.valueText
            color: theme.accent
            font.pixelSize: 20
            font.weight: Font.Medium
        }
    }

    WishSlider {
        id: slider
        objectName: root.objectName + "Slider"
        Layout.fillWidth: true
        from: root.from
        to: root.to
        stepSize: root.stepSize
        wish: root.value
        shown: root.shown
        onPicked: value => root.moved(value)
    }

    Item {
        visible: root.showBand || !isNaN(root.tickAt)
        Layout.fillWidth: true
        implicitHeight: 12
        Item {
            id: track
            x: slider.leftPadding + slider.handle.width / 2
            width: slider.availableWidth - slider.handle.width
            height: parent.height
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                height: 6
                radius: 3
                color: win.tint(theme.foreground, 0.12)
            }
            Rectangle {
                visible: root.showBand
                anchors.verticalCenter: parent.verticalCenter
                x: root.position(root.bandFrom) * track.width
                width: (root.position(root.bandTo) - root.position(root.bandFrom)) * track.width
                height: 6
                radius: 3
                color: win.tint(theme.accent, 0.5)
            }
            Rectangle {
                visible: !isNaN(root.tickAt)
                x: root.position(root.tickAt) * track.width - 1
                width: 2
                height: parent.height
                color: theme.accent
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        PlainLabel { text: root.scaleStart; color: theme.muted; font.pixelSize: 11 }
        PlainLabel {
            text: root.scaleMiddle
            color: theme.muted
            font.pixelSize: 11
            horizontalAlignment: Text.AlignHCenter
            Layout.fillWidth: true
        }
        PlainLabel { text: root.scaleEnd; color: theme.muted; font.pixelSize: 11 }
    }
}
