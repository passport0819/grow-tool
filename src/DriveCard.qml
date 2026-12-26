import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Whether the plan sets the controller: how to begin, what that does, and the
// way back to the user's own groups.
CardPanel {
    id: root
    spacing: 8
    // What will happen is shown before it can be started.
    property bool asking: false
    // Going back is asked for as well: a stray key or click must not do it.
    property bool leaving: false
    readonly property var preview: { plan.revision; driver.on; acinfinity.controllers; acinfinity.status; translator.language; return driver.preview() }
    function names(list) { return list.map(n => qsTr("“%1”").arg(n)).join(", ") }

    component Note: PlainLabel {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
    }
    component Small: Note { color: theme.muted; font.pixelSize: 12 }

    Heading { text: qsTr("CONTROLLER") }
    Note {
        objectName: "driveState"
        font.weight: Font.Medium
        color: driver.error !== "" || driver.inTheWay.length > 0 ? theme.warning : theme.foreground
        text: driver.waiting ? qsTr("Setting the controller …")
            : driver.error !== "" ? driver.error + (driver.unfinished ? " " + qsTr("Going back is not done yet; it is tried again.") : "")
            : !driver.on ? qsTr("The plan changes nothing on the controller.")
            : driver.inTheWay.length > 0 ? qsTr("Stopped: your group %1 is switched on for the same ports.").arg(root.names(driver.inTheWay))
            : driver.checking ? qsTr("Switched on. Now looking whether the controller runs it …")
            : qsTr("The plan sets the controller.")
    }
    Small {
        visible: driver.on && driver.writtenAt > 0
        text: qsTr("Last changed on %1.").arg(new Date(driver.writtenAt).toLocaleString(Qt.locale(), "d.M. HH:mm"))
    }
    Fold {
        visible: driver.on
        title: qsTr("How the plan sets it")
        Small {
            text: qsTr("A new value goes out on its day, and a change by hand after a minute; a notice tells you. While this computer is off, the last values go on.")
        }
        Small {
            text: qsTr("Change the values here, not in the groups “Grow Tool …” of the AC Infinity app: those are set back to the plan.")
        }
    }

    ColumnLayout {
        visible: root.asking && !driver.waiting
        Layout.fillWidth: true
        spacing: 6
        Note { text: qsTr("Ports 1 and 2 are switched as lamps, port 3 as the exhaust fan. Go on only if yours are connected like that.") }
        Note { text: qsTr("This is set now, and changed by the plan from then on:") }
        Note {
            objectName: "drivePreview"
            color: theme.accent
            lineHeight: 1.2
            text: root.preview.lines.join("\n")
        }
        Note {
            objectName: "driveOff"
            visible: root.preview.switchOff.length > 0
            text: qsTr("Your groups %1 are switched off. They stay on the controller unchanged, and one button brings them back. Their rules for other ports are taken along.").arg(root.names(root.preview.switchOff))
        }
        Small { text: qsTr("All automations are backed up first, and each change is read back. When the controller does not run the new groups within two minutes, yours are switched on again.") }
    }
    Small {
        objectName: "driveOffSince"
        visible: !driver.on && !driver.waiting && driver.writtenAt > 0
        text: qsTr("The plan has been off since %1.").arg(new Date(driver.writtenAt).toLocaleString(Qt.locale(), "d.M. HH:mm"))
    }
    Note {
        visible: root.leaving
        text: driver.before.length > 0 ? qsTr("Switch the plan off and your groups %1 on again?").arg(root.names(driver.before))
                                       : qsTr("Switch the plan off?")
    }
    Note {
        visible: root.asking && !root.preview.ready
        color: theme.warning
        text: root.preview.why
    }

    Flow {
        Layout.fillWidth: true
        spacing: 8
        ChipButton {
            objectName: "driveAsk"
            visible: !root.asking && !root.leaving && (!driver.on || driver.inTheWay.length > 0)
            enabled: !driver.waiting
            text: driver.on ? qsTr("Switch the plan on again …") : qsTr("Let the plan set the controller …")
            onClicked: root.asking = true
        }
        Button {
            objectName: "driveStart"
            visible: root.asking
            enabled: root.preview.ready && !driver.waiting
            Material.background: enabled ? theme.accent : undefined
            Material.foreground: enabled ? theme.accentForeground : undefined
            text: qsTr("Switch on now")
            onClicked: { root.asking = false; win.endTyping(); driver.takeOver() }
        }
        Button {
            // First while leaving, where the button before it was: a double
            // click ends here.
            objectName: "driveCancel"
            visible: root.asking || root.leaving
            flat: !root.leaving
            text: qsTr("Cancel")
            onClicked: { root.asking = false; root.leaving = false; win.endTyping() }
        }
        Button {
            objectName: "driveLeave"
            visible: root.leaving
            flat: true
            text: qsTr("Yes, switch it off")
            onClicked: { root.leaving = false; win.endTyping(); driver.giveBack() }
        }
        ChipButton {
            objectName: "driveBack"
            // Also while waiting, as the connection may be gone.
            visible: !root.asking && !root.leaving && (driver.on || driver.waiting || driver.unfinished || driver.before.length > 0)
            text: driver.before.length > 0 ? qsTr("Back to my groups") : qsTr("Switch the plan off")
            onClicked: root.leaving = true
        }
    }
}
