import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The sign-in to the controller's cloud, and where the soil sensors' gateway is.
CardPanel {
    objectName: "connectionsCard"
    spacing: 8

    Heading { text: qsTr("CONNECTIONS") }
    PlainLabel { text: qsTr("AC Infinity controller"); font.weight: Font.Medium }
    ColumnLayout {
        visible: acinfinity.status !== 2
        Layout.fillWidth: true
        spacing: 6
        TextField {
            id: emailField
            Layout.fillWidth: true
            placeholderText: qsTr("E-mail of your AC Infinity account")
            inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
            text: acinfinity.account
            Material.containerStyle: Material.Outlined
            Keys.onEscapePressed: win.endTyping()
        }
        TextField {
            id: passwordField
            objectName: "password"
            Layout.fillWidth: true
            placeholderText: qsTr("Password")
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            Material.containerStyle: Material.Outlined
            Keys.onReturnPressed: signInButton.clicked()
            Keys.onEnterPressed: signInButton.clicked()
            Keys.onEscapePressed: win.endTyping()
        }
        Button {
            id: signInButton
            Layout.alignment: Qt.AlignRight
            focusPolicy: Qt.NoFocus
            enabled: acinfinity.status !== 1
            text: qsTr("Sign in")
            onClicked: {
                // An on-screen keyboard may still hold the last
                // typed part as unconfirmed text, which the field's
                // text leaves out; the button takes no focus, so
                // nothing confirms it otherwise.
                Qt.inputMethod.commit()
                acinfinity.signIn(emailField.text, passwordField.text)
                passwordField.text = ""
                win.endTyping()
            }
        }
    }

    // Also while the cloud does not answer: the login is kept then.
    RowLayout {
        visible: acinfinity.hasLogin
        Layout.fillWidth: true
        PlainLabel {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: (acinfinity.status === 2 ? qsTr("Signed in as %1") : qsTr("Login kept for %1")).arg(acinfinity.account)
        }
        ChipButton {
            text: qsTr("Sign out")
            onClicked: acinfinity.signOut()
        }
    }
    SmallText {
        visible: acinfinity.message !== ""
        color: acinfinity.status === 3 ? theme.warning : theme.muted
        text: acinfinity.message
    }
    SmallText {
        text: history.canRecordInBackground
            ? qsTr("Through the AC Infinity cloud, as the phone app does: your login and the readings go to AC Infinity's servers. The login is kept in the desktop keyring, not in a file.")
            : qsTr("Through the AC Infinity cloud, as the phone app does: your login and the readings go to AC Infinity's servers. The login is kept on this device, encrypted with a key that stays in Android's keystore.")
    }
    SmallText {
        text: qsTr("The AC Infinity connection uses the same requests as the phone app; AC Infinity offers no public interface, so an update on their side can break it.")
    }

    Rectangle { Layout.fillWidth: true; Layout.topMargin: 6; Layout.bottomMargin: 6; implicitHeight: 1; color: win.tint(theme.foreground, 0.12) }

    PlainLabel { text: qsTr("Ecowitt gateway"); font.weight: Font.Medium }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        TextField {
            id: hostField
            objectName: "gateway"
            Layout.fillWidth: true
            // The short one where the long one would be cut off.
            placeholderText: width < 230 ? qsTr("e.g. 192.168.1.40") : qsTr("Address, e.g. 192.168.1.40")
            Accessible.name: qsTr("Ecowitt gateway")
            text: ecowitt.host
            inputMethodHints: Qt.ImhNoAutoUppercase
            Material.containerStyle: Material.Outlined
            onEditingFinished: ecowitt.host = text
            Keys.onReturnPressed: win.endTyping()
            Keys.onEnterPressed: win.endTyping()
            Keys.onEscapePressed: win.endTyping()
        }
        ChipButton {
            enabled: !ecowitt.searching
            text: ecowitt.searching ? qsTr("Searching …") : qsTr("Search")
            onClicked: ecowitt.search()
        }
    }
    SmallText {
        visible: ecowitt.message !== ""
        color: ecowitt.status === 3 ? theme.warning : theme.muted
        text: ecowitt.message
    }
    SmallText { text: qsTr("Asked directly on the home network; nothing goes to the Ecowitt cloud.") }
}
