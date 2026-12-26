import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

AppWindow {
    id: win
    width: 480
    height: 860
    minimumWidth: 380
    minimumHeight: 420
    visible: true
    title: qsTr("Grow Tool") + " · " + pageList[pages.currentIndex].title

    // The pages by number, and those numbers in the order of the tabs: what is
    // looked at every day first, what is set up once last.
    readonly property var pageList: [mixerPage, vpdPage, lightPage, tentPage, planPage, setupPage]
    readonly property var tabOrder: [3, 4, 0, 1, 2, 5]
    property bool helpVisible: false

    // The photos of the plants over the page: 0 one, 1 two days side by
    // side, 2 as a film; -1 closed. Begins with the photo of that id.
    property int photoMode: -1
    property string photoFirst: ""
    function showPhotos(mode, id) { endTyping(); photoFirst = id || ""; photoMode = mode }
    function closePhotos() { photoMode = -1; endTyping() }

    // The strains and the work on the plants, named the same on every page.
    function strainName(index) {
        const strain = climate.strains[index]
        return strain && strain.name !== "" ? strain.name : qsTr("Strain %1").arg(index + 1)
    }
    function careName(key) {
        return key === "topdress" ? qsTr("Top-dress the bloom fertiliser")
             : key === "stripBefore" ? qsTr("Defoliate and lollipop before flowering") : qsTr("Defoliate and lollipop in flowering")
    }
    function careText(care) {
        if (care.done !== "")
            return qsTr("Done on %1").arg(win.dayText(care.done))
        const left = win.daysUntil(care.date)
        const where = care.before ? qsTr("%1 days before the change").arg(-care.day) : qsTr("day %1 of flowering").arg(care.day + 1)
        return qsTr("%1, %2").arg(win.dayText(care.date)).arg(where) + ", "
            + (left > 1 ? qsTr("in %1 days").arg(left) : left === 1 ? qsTr("tomorrow") : left === 0 ? qsTr("today") : qsTr("past"))
    }

    function showPage(index) {
        tabs.currentIndex = tabOrder.indexOf(index)
        win.endTyping()
    }

    // To one card of another page, wherever that page was left.
    function showSetup(card) { showPage(5); setupPage.reveal(card) }
    function showPhotoQuestions() {
        showPage(4)
        if (planPage.item)
            planPage.item.revealPhotos()
    }
    // The keys go to what is on top: the help, the photos.
    readonly property bool pagesActive: !helpVisible && photoMode < 0

    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequences: ["Q", "Esc"]; enabled: !win.typing; context: Qt.ApplicationShortcut
        onActivated: win.helpVisible ? win.helpVisible = false : win.photoMode >= 0 ? win.closePhotos()
                     : pages.currentIndex === 4 && planPage.item && planPage.item.closeCard() ? undefined : Qt.quit() }
    // The tabs by their place, as they are shown.
    component TabKey: Shortcut {
        property int place
        sequence: String(place + 1)
        enabled: !win.typing && win.photoMode < 0
        context: Qt.ApplicationShortcut
        onActivated: win.showPage(win.tabOrder[place])
    }
    TabKey { place: 0 }
    TabKey { place: 1 }
    TabKey { place: 2 }
    TabKey { place: 3 }
    TabKey { place: 4 }
    TabKey { place: 5 }
    function turnPage(by) { showPage(tabOrder[(tabs.currentIndex + by + tabOrder.length) % tabOrder.length]) }
    Shortcut { sequence: "Ctrl+Tab"; enabled: win.photoMode < 0; context: Qt.ApplicationShortcut; onActivated: win.turnPage(1) }
    // The key sends Backtab with Shift held, which Qt compares as Shift+Tab.
    Shortcut { sequences: ["Ctrl+Shift+Tab", "Ctrl+Backtab"]; enabled: win.photoMode < 0; context: Qt.ApplicationShortcut; onActivated: win.turnPage(-1) }

    header: Item {
        visible: win.photoMode < 0
        implicitHeight: tabs.implicitHeight

        component PageTab: TabButton {
            focusPolicy: Qt.NoFocus
            leftPadding: 6
            rightPadding: 6
            // As wide as its word, and its part of what is left over: equal
            // tabs would cut the longest word off in a narrow window.
            width: implicitWidth + tabs.spare
            // The chosen tab reads in the text colour, the others muted; the
            // underline keeps the accent.
            Material.accent: theme.foreground
            Material.foreground: theme.muted
        }
        TabBar {
            id: tabs
            objectName: "tabs"
            // Not over the whole of a wide window: the way between two tabs stays short.
            width: Math.min(parent.width, 900)
            // A click on a tab ends typing, so the hidden page's field does not
            // keep the keys and the shortcuts work on the new page.
            onCurrentIndexChanged: win.endTyping()
            Material.background: theme.background
            readonly property real spare: {
                let words = 0
                for (let i = 0; i < count; ++i) {
                    const tab = itemAt(i)
                    if (tab)
                        words += tab.implicitWidth + spacing
                }
                return count === 0 ? 0 : Math.max(0, Math.floor((width - words) / count))
            }
            // In the order of tabOrder
            PageTab { text: qsTr("Tent") }
            PageTab { text: qsTr("Plan") }
            PageTab { text: qsTr("Water") }
            PageTab { text: qsTr("VPD") }
            PageTab { text: qsTr("Light") }
            PageTab { text: qsTr("Setup") }
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        StackLayout {
            id: pages
            anchors.fill: parent
            currentIndex: win.tabOrder[tabs.currentIndex]

            MixerPage { id: mixerPage; active: pages.currentIndex === 0 && win.pagesActive }
            VpdPage { id: vpdPage; active: pages.currentIndex === 1 && win.pagesActive }
            LightPage { id: lightPage; active: pages.currentIndex === 2 && win.pagesActive }
            TentPage { id: tentPage; active: pages.currentIndex === 3 && win.pagesActive }
            Loader {
                id: planPage
                objectName: "planPage"
                readonly property string title: qsTr("Plan")
                readonly property var helpRows: [
                    ["Ctrl+Z", qsTr("Take back the last change of a curve")],
                    ["Tab", qsTr("Go to the next curve")],
                    ["↑ ↓ ← →", qsTr("Move the chosen point by one step or day")],
                    ["Pg ↑ ↓", qsTr("Choose another point")],
                    ["Del", qsTr("Remove the chosen point")],
                    ["Shift ← →", qsTr("On the timeline: move the chosen day's work")],
                    ["← →", qsTr("On the timeline: choose a day")],
                    ["Home", qsTr("On the timeline: go to today")],
                    ["Enter", qsTr("On the timeline: open the chosen day")]
                ]
                active: typeof plan !== "undefined"
                sourceComponent: PlanPage { active: pages.currentIndex === 4 && win.pagesActive }
            }
            SetupPage { id: setupPage; active: pages.currentIndex === 5 && win.pagesActive }
        }

        Loader {
            id: photoViewer
            objectName: "photoViewer"
            anchors.fill: parent
            active: win.photoMode >= 0 && typeof photos !== "undefined"
            source: "qrc:/PhotoViewer.qml"
            onLoaded: item.forceActiveFocus()
        }

        Rectangle {
            anchors.fill: parent
            visible: win.helpVisible
            color: win.tint(theme.background, 0.85)
            MouseArea { anchors.fill: parent; onClicked: win.helpVisible = false }

            CardPanel {
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, 380)

                PlainLabel { text: qsTr("Keyboard shortcuts"); font.pixelSize: 16; font.weight: Font.DemiBold }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 16
                    rowSpacing: 6
                    Repeater {
                        model: (win.photoMode >= 0 ? [
                            ["← →", qsTr("Earlier or later photo")],
                            ["Space", qsTr("Play or pause the film")]
                        ] : win.pageList[pages.currentIndex].helpRows.concat([
                            ["1 – 6", qsTr("Tent, Plan, Water, VPD, Light or Setup (also Ctrl+Tab)")]
                        ])).concat([
                            ["?", qsTr("Show or hide this help")],
                            ["Q  Esc", win.photoMode >= 0 ? qsTr("Close the photos") : qsTr("Quit")]
                        ])
                        delegate: RowLayout {
                            required property var modelData
                            Layout.columnSpan: 2
                            spacing: 16
                            PlainLabel { text: modelData[0]; color: theme.accent; Layout.preferredWidth: 60; font.weight: Font.Medium }
                            PlainLabel { text: modelData[1]; Layout.fillWidth: true; wrapMode: Text.Wrap }
                        }
                    }
                }
            }
        }
    }
}
