import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The photos of the plants from the phone: how the last look at the phone
// went, the ones the user is asked about, and the ways to look at them.
CardPanel {
    id: root
    objectName: "photoCard"
    spacing: 10

    readonly property var plants: { photos.revision; return photos.plants() }
    readonly property var unsure: { photos.revision; return photos.unsure() }
    readonly property bool looking: photos.status === 1

    RowLayout {
        Layout.fillWidth: true
        Heading { text: qsTr("PHOTOS OF THE PLANTS") }
        ChipButton {
            objectName: "photosLook"
            enabled: !root.looking && plan.growKnown
            text: qsTr("Look now")
            onClicked: photos.look()
        }
    }
    PlainLabel {
        objectName: "photosState"
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: photos.status === 3 ? theme.warning : theme.muted
        text: {
            const have = root.plants.length === 0 ? qsTr("No photos yet.")
                : qsTr("%1 photos, the latest of %2.").arg(root.plants.length).arg(win.dayText(root.plants[root.plants.length - 1].date))
            const now = !plan.growKnown ? qsTr("Enter the first day of the grow on the Setup page, then the photos taken since are fetched.")
                : root.looking ? (photos.waiting > 0 ? qsTr("Fetching from the phone, %1 to go.").arg(photos.waiting) : qsTr("Looking at the phone…"))
                : photos.status === 2 ? qsTr("The phone cannot be reached now. It is tried again by itself.")
                : photos.error
            return now === "" ? have : have + " " + now
        }
    }

    // All of them, the newest first; a click shows one large
    ListView {
        id: row
        objectName: "photosRow"
        Layout.fillWidth: true
        Layout.preferredHeight: 128
        visible: count > 0
        orientation: ListView.Horizontal
        spacing: 8
        clip: true
        model: root.plants.length
        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
        delegate: Column {
            id: shot
            required property int index
            readonly property var photo: root.plants[root.plants.length - 1 - index] || {id: "", date: "", thumb: ""}
            function open() { win.showPhotos(0, photo.id) }
            objectName: "photosRow:" + index
            width: 100
            spacing: 2
            activeFocusOnTab: true
            Keys.onSpacePressed: open()
            Keys.onReturnPressed: open()
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Photos of %1: %2").arg(win.dayText(photo.date)).arg(1)
            Accessible.focusable: true
            Accessible.onPressAction: open()
            Image {
                width: parent.width; height: 94
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
                sourceSize.width: 320
                source: shot.photo.thumb
                Rectangle { anchors.fill: parent; color: "transparent"; border.width: shot.activeFocus ? 2 : 0; border.color: theme.foreground }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: shot.open() }
            }
            PlainLabel { text: win.dayText(shot.photo.date); font.pixelSize: 11; color: theme.muted }
        }
    }

    Flow {
        Layout.fillWidth: true
        spacing: 6
        visible: root.plants.length > 0
        ChipButton {
            objectName: "photosFilm"
            enabled: root.plants.length > 1
            text: qsTr("Play as a film")
            onClicked: win.showPhotos(2)
        }
        ChipButton {
            objectName: "photosCompare"
            enabled: root.plants.length > 1
            text: qsTr("Compare two days")
            onClicked: win.showPhotos(1)
        }
    }

    // Those the computer could not tell
    PlainLabel {
        visible: root.unsure.length > 0
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: qsTr("Are these your plants? %1 to say.").arg(root.unsure.length)
    }
    ListView {
        id: strip
        objectName: "photosUnsure"
        Layout.fillWidth: true
        Layout.preferredHeight: 176
        visible: count > 0
        orientation: ListView.Horizontal
        spacing: 8
        clip: true
        model: root.unsure.length
        ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }
        delegate: Column {
            id: entry
            required property int index
            readonly property var photo: root.unsure[index] || {id: "", date: "", thumb: ""}
            width: 120
            spacing: 2
            Image {
                width: parent.width; height: 100
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
                sourceSize.width: 320
                source: entry.photo.thumb
                Accessible.role: Accessible.Graphic
                Accessible.name: win.dayText(entry.photo.date)
            }
            PlainLabel { text: win.dayText(entry.photo.date); font.pixelSize: 11; color: theme.muted }
            Row {
                spacing: 4
                component Say: ToolButton {
                    property string name
                    width: 58; height: 36
                    focusPolicy: Qt.TabFocus
                    font.pixelSize: 16
                    Accessible.name: name
                }
                Say { objectName: "photoYes:" + entry.index; text: "✓"; name: qsTr("Yes, my plants"); onClicked: photos.decide(entry.photo.id, true) }
                Say { objectName: "photoNo:" + entry.index; text: "✕"; name: qsTr("No, something else"); onClicked: photos.decide(entry.photo.id, false) }
            }
        }
    }
    Flow {
        Layout.fillWidth: true
        spacing: 6
        visible: root.unsure.length > 1 || photos.canUndo || (photos.sortedOut > 0 && !root.looking)
        ChipButton {
            objectName: "photosAllYes"
            visible: root.unsure.length > 1
            text: qsTr("All are")
            onClicked: photos.decideAll(true)
        }
        ChipButton {
            objectName: "photosAllNo"
            visible: root.unsure.length > 1
            text: qsTr("None is")
            onClicked: photos.decideAll(false)
        }
        ChipButton {
            objectName: "photosUndo"
            visible: photos.canUndo
            text: qsTr("Take back")
            onClicked: photos.undo()
        }
        ChipButton {
            objectName: "photosSortedOut"
            visible: photos.sortedOut > 0 && !root.looking
            text: qsTr("%1 sorted out: ask me").arg(photos.sortedOut)
            onClicked: photos.askAboutSortedOut()
        }
    }
    Fold {
        title: qsTr("What happens with the photos")
        SmallText {
            text: (photos.recognizes ? qsTr("This computer looks for the plants in the photos of the phone's camera since the first day of the grow.")
                                     : qsTr("The photos of the phone's camera since the first day of the grow are asked about here."))
                + " " + qsTr("They stay on this computer, smaller and without the place. Those that are not of the plants are not kept.")
        }
    }
}
