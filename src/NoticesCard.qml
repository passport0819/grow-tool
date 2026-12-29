import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The phone's notices: which kinds are wanted, and what Android has to allow.
CardPanel {
    id: card
    objectName: "noticesCard"
    spacing: 10

    readonly property var look: notices.lately
    // Only where it was asked: with a login, and for one of the first four kinds.
    readonly property bool unanswered: look.last !== undefined && !look.reached && acinfinity.hasLogin
        && ["warm", "cold", "humid", "missing"].some(kind => alerts.watched[kind] === true)
    // A limit without needless decimals.
    function limit(value) { return win.fmt(value, Math.round(value * 10) % 10 === 0 ? 0 : 1) }

    component Kind: RowLayout {
        id: row
        property string kind
        property string title
        property string detail
        Layout.fillWidth: true
        spacing: 8
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            PlainLabel { Layout.fillWidth: true; wrapMode: Text.Wrap; text: row.title }
            SmallText { objectName: "noticeLimit:" + row.kind; text: row.detail }
        }
        Switch {
            objectName: "notice:" + row.kind
            focusPolicy: Qt.TabFocus
            Accessible.name: row.title
            checked: alerts.watched[row.kind] === true
            onToggled: alerts.setWatched(row.kind, checked)
        }
    }

    Heading { text: qsTr("NOTICES") }
    SmallText {
        objectName: "noticesHow"
        color: notices.refused ? theme.warning : theme.muted
        text: notices.looking ? qsTr("The phone looks at the tent about every quarter of an hour, also while the app is closed.")
            : notices.refused ? qsTr("Android did not agree to look at the tent. Open the app again later.")
            : notices.wanted ? qsTr("Nothing to look at yet: sign in above, or give a pot a limit.")
            : qsTr("Everything is switched off: the phone does not look at the tent.")
    }

    // Without this nothing below comes through.
    ColumnLayout {
        objectName: "noticesBlocked"
        visible: notices.looking && !notices.allowed
        Layout.fillWidth: true
        spacing: 6
        WarningBox { text: qsTr("Android does not let all notices of this app through.") }
        ChipButton {
            objectName: "noticesOpenSettings"
            Layout.alignment: Qt.AlignRight
            text: qsTr("Open the settings")
            onClicked: notices.openSettings()
        }
    }

    Kind { kind: "warm"; title: qsTr("Too warm"); detail: qsTr("Above %1 °C").arg(card.limit(alerts.tooWarm)) }
    Kind { kind: "cold"; title: qsTr("Too cold"); detail: qsTr("Below %1 °C").arg(card.limit(alerts.tooCold)) }
    Kind { kind: "humid"; title: qsTr("Too humid"); detail: qsTr("Above %1 % humidity").arg(card.limit(alerts.tooHumid)) }
    Kind { kind: "missing"; title: qsTr("Controller unreachable"); detail: qsTr("No readings for half an hour") }
    Kind { kind: "soil"; title: qsTr("Time to water"); detail: qsTr("At home only, where the soil sensors answer. A pot with a limit also tells of a low sensor battery.") }

    // Each pot has its own limit.
    ColumnLayout {
        objectName: "noticePots"
        visible: alerts.watched.soil === true && win.soilNumbers !== ""
        Layout.fillWidth: true
        spacing: 6
        PlainLabel { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("Tell me to water below (0 = never)") }
        Repeater {
            model: win.soilNumbers === "" ? [] : win.soilNumbers.split(",")
            delegate: NumberField {
                required property string modelData   // the channel's number
                objectName: "noticePot:" + modelData
                Layout.fillWidth: true
                label: win.soilName(modelData)
                accessibleName: qsTr("Tell me to water below (0 = never)") + ", " + label
                unit: "%"
                unitWidth: 24
                decimals: 0
                minimum: 0
                late: true
                value: alerts.soilBelow[modelData] !== undefined ? alerts.soilBelow[modelData] : 0
                onEdited: value => alerts.setSoilBelow(Number(modelData), value)
            }
        }
    }

    SmallText { text: qsTr("A notice comes after about a quarter of an hour outside these values, and once a day while it lasts.") + " " + qsTr("A low sensor battery is told once a week.") }

    ColumnLayout {
        objectName: "noticesHeldBack"
        visible: notices.looking && !notices.unrestricted
        Layout.fillWidth: true
        spacing: 6
        SmallText { text: qsTr("To save power Android may hold the looks back for hours while the phone lies still, at night for example.") }
        ChipButton {
            objectName: "noticesUnrestrict"
            Layout.alignment: Qt.AlignRight
            text: qsTr("Do not hold back")
            onClicked: notices.askUnrestricted()
        }
    }

    SmallText {
        objectName: "noticesLately"
        visible: notices.looking
        color: card.unanswered ? theme.warning : theme.muted
        text: {
            translator.language
            if (card.look.last === undefined)
                return qsTr("There has been no look yet.")
            const at = new Date(card.look.last)
            const when = at.toDateString() === new Date().toDateString() ? at.toLocaleTimeString(Qt.locale(), "HH:mm")
                                                                         : at.toLocaleString(Qt.locale(), "d.M. HH:mm")
            const last = qsTr("Last look: %1.").arg(when)
            const more = card.look.count > 1 ? " " + qsTr("%1 in 24 hours, the longest pause was %2 minutes.").arg(card.look.count).arg(card.look.longest) : ""
            return last + (card.unanswered ? " " + qsTr("The AC Infinity cloud did not answer.") : "") + more
        }
    }
    WarningBox { text: alerts.saveError }
}
