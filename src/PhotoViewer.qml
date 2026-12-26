import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The photos of the plants over the whole window: one with what was measured
// when it was taken, two days side by side, or all days as a film. Left and
// Right turn the pages, Space plays and pauses the film, Escape closes.
Rectangle {
    id: root
    objectName: "photoView"
    color: theme.background
    focus: true

    readonly property var all: { photos.revision; return photos.plants() }
    // For the film: the last photo of every day.
    readonly property var daily: all.filter((p, i) => i + 1 === all.length || all[i + 1].date !== p.date)
    readonly property int mode: win.photoMode
    // The photo shown, on the left when comparing; the one on the right; the film's.
    property int at: 0
    property int other: 0
    property int frame: 0
    property bool playing: false
    property int speed: 1
    readonly property var pauses: [1600, 800, 300]

    Component.onCompleted: {
        before = all
        beforeDaily = daily
        const first = all.findIndex(p => p.id === win.photoFirst)
        other = all.length - 1
        at = first >= 0 ? first : mode === 1 ? 0 : other
        playing = mode === 2 && daily.length > 1
    }
    // The lists as they were before a change. A photo that is shown stays when
    // others come in before it; when it is taken away, the next one follows.
    property var before: []
    property var beforeDaily: []
    function placeNow(was, at, now, same) {
        for (let i = at; i < was.length; ++i) {
            const found = now.findIndex(p => same(p, was[i]))
            if (found >= 0)
                return found
        }
        return Math.max(0, Math.min(at, now.length - 1))
    }
    onAllChanged: {
        if (all.length === 0) {
            if (win.photoMode >= 0)
                Qt.callLater(win.closePhotos)
            return
        }
        const days = all.filter((p, i) => i + 1 === all.length || all[i + 1].date !== p.date)
        if (before.length > 0) {
            at = placeNow(before, at, all, (a, b) => a.id === b.id)
            other = placeNow(before, other, all, (a, b) => a.id === b.id)
            frame = placeNow(beforeDaily, frame, days, (a, b) => a.date === b.date)
        }
        before = all
        beforeDaily = days
    }

    function go(mode) {
        if (mode === 2)
            frame = Math.max(0, daily.findIndex(p => p.date === (all[at] || {}).date))
        playing = false
        win.photoMode = mode
    }
    function play() {
        if (!playing && frame >= daily.length - 1)
            frame = 0
        playing = !playing
    }
    function step(by) {
        if (mode === 2) {
            playing = false
            frame = Math.max(0, Math.min(daily.length - 1, frame + by))
        } else {
            at = Math.max(0, Math.min(all.length - 1, at + by))
        }
    }
    Keys.enabled: !win.helpVisible
    Keys.onLeftPressed: step(-1)
    Keys.onRightPressed: step(1)
    Keys.onSpacePressed: if (mode === 2) play()

    // The day of the grow a photo belongs to, as the timeline says it.
    function dayOf(photo) {
        plan.revision
        const utc = iso => Date.UTC(iso.slice(0, 4), iso.slice(5, 7) - 1, iso.slice(8))
        const x = Math.round((utc(photo.date) - utc(plan.dayInfo(0).date)) / 86400000)
        if (x < 0 || x >= plan.days)
            return ""
        const bloom = x >= plan.bloomAt && (plan.flipped || x !== plan.todayAt), day = bloom ? x - plan.bloomAt : x
        return (bloom ? qsTr("Flowering, day %1 (week %2)") : qsTr("Growth, day %1 (week %2)")).arg(day + 1).arg(Math.floor(day / 7) + 1)
    }
    function measured(photo) {
        history.count
        const m = history.at(photo.time), out = []
        if (m.temperature !== undefined) out.push(win.fmt(m.temperature, 1) + " °C")
        if (m.humidity !== undefined) out.push(win.fmt(m.humidity, 0) + " %")
        if (m.vpd !== undefined) out.push(win.fmt(m.vpd, 2) + " kPa")
        if (m.light !== undefined) out.push(m.light > 0 ? qsTr("Light level %1").arg(win.fmt(m.light, 0)) : qsTr("Light off"))
        return out.length === 0 ? qsTr("Nothing was recorded then.") : out.join("  ·  ") + (m.mean ? "  " + qsTr("(means of the day)") : "")
    }
    function timeOf(photo) { const d = new Date(photo.time); return d.getHours() + ":" + String(d.getMinutes()).padStart(2, "0") }

    MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: {} }

    // A photo with its day and its values
    component Shot: ColumnLayout {
        id: shot
        property var photo: null
        property string name
        readonly property bool ready: picture.status === Image.Ready || picture.status === Image.Error
        spacing: 2
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Image {
                id: picture
                objectName: shot.name + "Picture"
                anchors.fill: parent
                asynchronous: true
                // Keeps the last one until the next is there, so nothing flickers.
                retainWhileLoading: true
                autoTransform: true
                fillMode: Image.PreserveAspectFit
                source: shot.photo ? shot.photo.image : ""
                Accessible.role: Accessible.Graphic
                Accessible.name: day.text
            }
            PlainLabel {
                anchors.centerIn: parent
                visible: picture.status === Image.Error
                color: theme.muted
                text: qsTr("This photo cannot be shown.")
            }
        }
        PlainLabel {
            id: day
            objectName: shot.name + "Day"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            font.pixelSize: 16
            font.weight: Font.Medium
            text: {
                if (!shot.photo) return ""
                const stage = root.dayOf(shot.photo)
                return win.dayText(shot.photo.date) + ", " + root.timeOf(shot.photo) + (stage === "" ? "" : "  ·  " + stage)
            }
        }
        PlainLabel {
            objectName: shot.name + "Values"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: theme.muted
            text: shot.photo ? root.measured(shot.photo) : ""
        }
    }
    component Turn: ToolButton {
        property string label
        implicitWidth: 44; implicitHeight: 40
        focusPolicy: Qt.TabFocus
        font.pixelSize: 22
        Accessible.name: label
    }
    // Earlier, later, and a slider to get far quickly
    component Pager: RowLayout {
        id: pager
        property int value: 0
        property int count: 0
        property string name
        signal moved(int to)
        Turn { objectName: pager.name + "Back"; text: "‹"; label: qsTr("Earlier photo"); enabled: pager.value > 0; onClicked: pager.moved(pager.value - 1) }
        Slider {
            objectName: pager.name + "Slider"
            Layout.fillWidth: true
            focusPolicy: Qt.TabFocus
            from: 0; to: Math.max(1, pager.count - 1); stepSize: 1
            enabled: pager.count > 1
            value: pager.value
            Accessible.name: qsTr("Day of the photo")
            onMoved: {
                pager.moved(Math.round(value))
                value = Qt.binding(() => pager.value)
            }
        }
        Turn { objectName: pager.name + "On"; text: "›"; label: qsTr("Later photo"); enabled: pager.value < pager.count - 1; onClicked: pager.moved(pager.value + 1) }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            StageChips {
                objectName: "photoModes"
                Layout.fillWidth: true
                Layout.maximumWidth: 420
                names: [qsTr("One photo"), qsTr("Compare"), qsTr("Film")]
                current: root.mode
                onPicked: index => { root.go(index); root.forceActiveFocus() }
            }
            Item { Layout.fillWidth: true }
            Turn { objectName: "photoClose"; text: "✕"; font.pixelSize: 18; label: qsTr("Close"); onClicked: win.closePhotos() }
        }

        // One
        Shot {
            id: one
            name: "photoOne"
            visible: root.mode === 0
            Layout.fillWidth: true; Layout.fillHeight: true
            photo: root.mode === 0 ? root.all[root.at] || null : null
        }
        Pager {
            name: "photoOne"
            visible: root.mode === 0
            Layout.fillWidth: true
            value: root.at; count: root.all.length
            onMoved: to => root.at = to
        }
        Button {
            objectName: "photoNotMine"
            visible: root.mode === 0
            Layout.alignment: Qt.AlignHCenter
            flat: true; focusPolicy: Qt.TabFocus
            // Until the photo is there, the one before it is still seen.
            enabled: one.ready
            text: qsTr("Not my plants, take it away")
            onClicked: { photos.decide(root.all[root.at].id, false); root.forceActiveFocus() }
        }

        // Two, beside each other where there is room
        GridLayout {
            visible: root.mode === 1
            Layout.fillWidth: true; Layout.fillHeight: true
            columns: width > height * 0.8 ? 2 : 1
            columnSpacing: 12; rowSpacing: 8
            Repeater {
                model: 2
                delegate: ColumnLayout {
                    id: side
                    required property int index
                    readonly property string name: index === 0 ? "photoLeft" : "photoRight"
                    Layout.fillWidth: true; Layout.fillHeight: true
                    Layout.preferredWidth: 1; Layout.preferredHeight: 1
                    Shot {
                        name: side.name
                        Layout.fillWidth: true; Layout.fillHeight: true
                        photo: root.mode === 1 ? root.all[side.index === 0 ? root.at : root.other] || null : null
                    }
                    Pager {
                        name: side.name
                        Layout.fillWidth: true
                        value: side.index === 0 ? root.at : root.other; count: root.all.length
                        onMoved: to => side.index === 0 ? root.at = to : root.other = to
                    }
                }
            }
        }

        // All days
        Shot {
            id: film
            name: "photoFilm"
            visible: root.mode === 2
            Layout.fillWidth: true; Layout.fillHeight: true
            photo: root.mode === 2 ? root.daily[root.frame] || null : null
        }
        // The next one, so that it is there when its turn comes.
        Image { visible: false; asynchronous: true; source: root.mode === 2 && root.daily[root.frame + 1] ? root.daily[root.frame + 1].image : "" }
        Timer {
            interval: root.pauses[root.speed]
            repeat: true
            running: root.playing && root.mode === 2 && film.ready
            onTriggered: root.frame < root.daily.length - 1 ? root.frame += 1 : root.playing = false
        }
        Pager {
            name: "photoFilm"
            visible: root.mode === 2
            Layout.fillWidth: true
            value: root.frame; count: root.daily.length
            onMoved: to => { root.playing = false; root.frame = to }
        }
        RowLayout {
            visible: root.mode === 2
            Layout.alignment: Qt.AlignHCenter
            Layout.maximumWidth: 420
            spacing: 8
            Button {
                objectName: "photoPlay"
                focusPolicy: Qt.TabFocus
                enabled: root.daily.length > 1
                text: root.playing ? qsTr("Pause") : qsTr("Play")
                onClicked: { root.play(); root.forceActiveFocus() }
            }
            StageChips {
                objectName: "photoSpeed"
                Layout.fillWidth: true
                names: [qsTr("Slow"), qsTr("Normal"), qsTr("Fast")]
                current: root.speed
                onPicked: index => { root.speed = index; root.forceActiveFocus() }
            }
        }
    }
}
