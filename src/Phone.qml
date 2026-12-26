import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The Grow Tool on a phone: the tent now, its history, and what is set up
// once. The numbers come from the same parts as the desktop's Tent page.
AppWindow {
    id: win
    width: 412
    height: 860
    visible: true
    title: qsTr("Grow Tool")

    // 0 now, 1 the history, 2 the setup.
    property int page: 0
    onPageChanged: endTyping()

    TentData { id: tent }

    function openHistory(metrics) {
        tent.metrics = metrics
        tent.hours = 24
        page = 1
    }
    // The connections stand at the top.
    function showSetup(card) {
        setup.contentY = 0
        page = 2
    }

    // The back gesture closes the window: it leads to the first page, and from
    // there behind the other apps. Only when the system asks the app itself to
    // quit does the window close; refusing then would leave the app hanging
    // (see QuitWatch).
    property bool quitting: false
    onClosing: (close) => {
        if (win.quitting)
            return
        close.accepted = false
        if (win.page !== 0)
            win.page = 0
        else if (typeof device !== "undefined")
            device.toBackground()
    }

    footer: TabBar {
        objectName: "phoneTabs"
        currentIndex: win.page
        Material.background: theme.surface
        component PageTab: TabButton {
            property int place
            height: 60
            display: AbstractButton.TextUnderIcon
            focusPolicy: Qt.NoFocus
            font.pixelSize: 12
            font.capitalization: Font.MixedCase
            icon.width: 22
            icon.height: 22
            Material.accent: theme.accent
            Material.foreground: theme.muted
            onClicked: win.page = place
        }
        PageTab { place: 0; text: qsTr("Now"); icon.source: "qrc:/icons/now.svg" }
        PageTab { place: 1; text: qsTr("History"); icon.source: "qrc:/icons/history.svg" }
        PageTab { place: 2; text: qsTr("Setup"); icon.source: "qrc:/icons/setup.svg" }
    }

    StackLayout {
        anchors.fill: parent
        currentIndex: win.page
        PhoneNow { source: tent }
        PhoneHistory { source: tent }
        PhoneSetup { id: setup }
    }
}
