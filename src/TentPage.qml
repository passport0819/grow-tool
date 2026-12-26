import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The grow room as it is now: what is wrong, the air from the AC Infinity
// controller, soil moisture from Ecowitt sensors, the devices on the
// controller's ports, what is due, and the readings over time. All of it is
// set up on the Setup page.
ScrollView {
    id: page
    contentWidth: availableWidth

    property bool active: false
    // What there is to show, the same as on the phone.
    TentData { id: tent }
    property alias metrics: tent.metrics
    property alias hours: tent.hours
    readonly property alias metricChoices: tent.metricChoices
    readonly property alias metricGroups: tent.metricGroups
    function toggleMetric(key) { tent.toggleMetric(key) }
    property string notice: ""
    // The port whose controls are open, 0 for none.
    property int openPort: 0
    property alias figuresOpen: historyPanel.figuresOpen

    readonly property string title: qsTr("Tent")
    readonly property var helpRows: [
        ["R", qsTr("Fetch the readings now")]
    ]
    readonly property var modeNames: [qsTr("Off"), qsTr("On"), qsTr("Auto")]
    // Work on the plants that is due within three days, or past and not ticked.
    readonly property var careDue: {
        // Without the first day of the grow all other days are assumed.
        if (typeof plan === "undefined" || !plan.growKnown)
            return []
        plan.revision
        return plan.care().filter(c => c.done === "" && win.daysUntil(c.date) <= 3)
    }

    Shortcut { sequence: "R"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: tent.refreshAll() }

    Connections {
        target: acinfinity
        function onPortChanged(ok, message) {
            page.notice = ok ? qsTr("Sent to the controller.") : message
            noticeTimer.restart()
        }
    }
    Timer { id: noticeTimer; interval: 5000; onTriggered: page.notice = "" }

    ColumnLayout {
        width: page.availableWidth
        spacing: 16

        TapHandler { onTapped: win.endTyping() }

        // What needs a look, over the whole width; nothing of it shows while all is well.
        ColumnLayout {
            id: notices
            visible: tent.lightDropText !== "" || tent.lightOff
                     || history.error !== "" || tent.lost
            Layout.fillWidth: true
            Layout.topMargin: 16
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.maximumWidth: grid.Layout.maximumWidth
            spacing: 8

            // A lamp step-up set up by weekday starts again after a week
            // unless the light automation is set to every day.
            PlainLabel {
                objectName: "lightDropNotice"
                Layout.fillWidth: true
                visible: text !== ""
                wrapMode: Text.Wrap
                color: theme.warning
                text: tent.lightDropText
            }

            // Light outside the target range of the chosen stage, only while a lamp is on.
            CardPanel {
                objectName: "lightWarning"
                visible: tent.lightOff
                color: Qt.tint(theme.surface, win.tint(theme.warning, 0.14))
                border.width: 0
                spacing: 4

                PlainLabel {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.weight: Font.Medium
                    color: theme.warning
                    text: tent.lightOffText
                }
                PlainLabel {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: tent.lightOffDetail
                }
                PlainLabel {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.muted
                    font.pixelSize: 12
                    objectName: "lightWarningNote"
                    // Whether every lamp that is on runs at a level with a measured share.
                    readonly property bool measured: tent.lamps.levels.every(l => l === 0 || light.measuredLevels[l])
                    text: measured
                        ? qsTr("Worked out from your measured value for this level; the stage and measured values are set on the Light page.")
                        : qsTr("Level to light is an assumption (level N = N × 10 %); the stage and measured values are set on the Light page.")
                }
            }
            WarningBox { text: history.error }

            // Without a controller there is little to see here, and while the
            // cloud does not answer the readings below stay as they were.
            CardPanel {
                objectName: "notConnected"
                visible: tent.lost
                spacing: 8
                PlainLabel {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: tent.lostText
                }
                ChipButton {
                    objectName: "openConnections"
                    visible: acinfinity.status !== 1
                    text: qsTr("Open the connections")
                    onClicked: win.showSetup("connections")
                }
            }
        }

        Columns {
            id: grid
            Layout.topMargin: notices.visible ? 0 : 16
            room: page.availableWidth

            Block {
                // Air
                CardPanel {
                    visible: tent.controller !== null
                    color: Qt.tint(theme.surface, win.tint(theme.accent, 0.12))
                    border.width: 0
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        Heading { text: qsTr("AIR") }
                        PlainLabel {
                            text: tent.controller ? (tent.controller.online ? tent.age(acinfinity.updated) : qsTr("Controller offline")) : ""
                            color: tent.controller && !tent.controller.online ? theme.warning : theme.muted
                            font.pixelSize: 12
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 3
                        columnSpacing: 8
                        rowSpacing: 0
                        uniformCellWidths: true
                        component Name: PlainLabel { color: theme.muted; font.pixelSize: 12; Layout.fillWidth: true; elide: Text.ElideRight }
                        // The unit small, so that three of them fit a narrow column.
                        component Value: Row {
                            property alias number: number.text
                            property alias unit: unit.text
                            spacing: 4
                            PlainLabel { id: number; font.pixelSize: 26; font.weight: Font.Medium; color: theme.accent }
                            PlainLabel { id: unit; anchors.baseline: number.baseline; font.pixelSize: 13; color: theme.muted }
                        }
                        Name { text: qsTr("Temperature") }
                        Name { text: qsTr("Humidity") }
                        Name { text: qsTr("Leaf VPD") }
                        Value { unit: "°C"; number: tent.value(tent.controller ? tent.controller.temperature : NaN, 1, "") }
                        Value { unit: "%"; number: tent.value(tent.controller ? tent.controller.humidity : NaN, 0, "") }
                        Value { objectName: "airVpd"; unit: "kPa"; number: tent.value(tent.leafVpd, 2, "") }
                        Item { implicitHeight: 1 }
                        Item { implicitHeight: 1 }
                        // How good that is for the stage, as on the VPD page
                        Name {
                            objectName: "airZone"
                            color: tent.airZone === 0 ? theme.warning : theme.muted
                            text: tent.airZoneName
                        }
                    }
                    Fold {
                        small: true
                        title: qsTr("About the leaf VPD")
                        SmallText {
                            text: qsTr("Leaf VPD with your leaf offset of %1 °C from the VPD page; the controller shows %2.")
                                      .arg(win.fmt(climate.leafOffset, 1))
                                      .arg(tent.value(tent.controller ? tent.controller.vpd : NaN, 2, " kPa"))
                        }
                    }
                }

                // Soil
                CardPanel {
                    objectName: "soilCard"
                    visible: win.soilNumbers !== "" || ecowitt.status === 3
                    spacing: 12

                    RowLayout {
                        Layout.fillWidth: true
                        Heading { text: qsTr("SOIL MOISTURE") }
                        PlainLabel { text: tent.age(ecowitt.updated); color: theme.muted; font.pixelSize: 12 }
                    }
                    SmallText {
                        visible: ecowitt.status === 3
                        color: theme.warning
                        text: ecowitt.message
                    }

                    Repeater {
                        model: win.soilNumbers === "" ? [] : win.soilNumbers.split(",")
                        delegate: SoilRow {
                            required property string modelData   // the channel's number
                            number: modelData
                            source: tent
                        }
                    }
                }

                // Where the grow is, and what is due
                CardPanel {
                    objectName: "growCard"
                    spacing: 6

                    RowLayout {
                        Layout.fillWidth: true
                        Heading { text: qsTr("THIS GROW") }
                        ChipButton {
                            objectName: "growChange"
                            Layout.topMargin: -8
                            Layout.bottomMargin: -8
                            text: qsTr("Change")
                            Accessible.name: qsTr("Change the stage, the days and the strains")
                            onClicked: win.showSetup("")
                        }
                    }
                    PlainLabel {
                        objectName: "growNow"
                        visible: text !== ""
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 16
                        font.weight: Font.Medium
                        text: tent.growText
                    }
                    SmallText {
                        objectName: "growStage"
                        // The chosen stage, which all warnings go by; the days say nothing of it.
                        text: qsTr("Stage: %1").arg(tent.lightStageName)
                            + (tent.growDay <= 0 ? " · " + qsTr("The first day of the grow is not entered yet.") : tent.bloomDay > 0 ? " · " + qsTr("Day %1 of the grow").arg(tent.growDay) : "")
                    }
                    Repeater {
                        model: climate.strains.length
                        delegate: PlainLabel {
                            required property int index
                            readonly property var strain: climate.strains[index] ?? {from: "", to: "", late: ""}
                            readonly property int first: { history.count; return win.daysUntil(strain.from) }
                            readonly property int last: { history.count; return win.daysUntil(strain.to) }
                            readonly property int late: { history.count; return win.daysUntil(strain.late) }
                            objectName: "tentHarvest:" + index
                            Layout.fillWidth: true
                            visible: strain.from !== ""
                            wrapMode: Text.Wrap
                            text: (first > 1 ? qsTr("%1: harvest from %2, in %3 days").arg(win.strainName(index)).arg(win.dayText(strain.from)).arg(first)
                                 : first === 1 ? qsTr("%1: harvest from tomorrow").arg(win.strainName(index))
                                 : last >= 0 ? qsTr("%1: harvest window open until %2").arg(win.strainName(index)).arg(win.dayText(strain.to))
                                 : late >= 0 ? qsTr("%1: after the harvest window, often still ripening until %2").arg(win.strainName(index)).arg(win.dayText(strain.late))
                                             : qsTr("%1: harvest window past since %2").arg(win.strainName(index)).arg(win.dayText(strain.to)))
                        }
                    }
                    PlainLabel {
                        visible: page.careDue.length > 0
                        Layout.topMargin: 8
                        text: qsTr("Due now")
                        color: theme.muted
                        font.pixelSize: 12
                    }
                    Repeater {
                        model: page.careDue.length
                        delegate: CareRow {
                            required property int index
                            care: page.careDue[index] ?? {key: "", done: "", date: "", day: 0, before: false}
                            prefix: "tent:"
                            name: win.careName(care.key)
                            when: care.key === "" ? "" : win.careText(care)
                            Layout.fillWidth: true
                        }
                    }
                    ChipButton {
                        objectName: "tentPhotos"
                        readonly property int unsure: { if (typeof photos === "undefined") return 0; photos.revision; return photos.unsure().length }
                        visible: unsure > 0
                        Layout.topMargin: 6
                        text: qsTr("Are these your plants? %1 to say.").arg(unsure)
                        onClicked: win.showPhotoQuestions()
                    }
                }
            }

            // Devices on the controller's ports
            Block {
                place: 1
                column: grid.count === 1 ? 0 : 1
                shown: tent.portNumbers !== ""

                CardPanel {
                    spacing: 4

                    Heading { text: qsTr("DEVICES"); Layout.bottomMargin: 4 }

                    Repeater {
                        // By number, so that a row stays the same one, with the
                        // focus it has, when new readings come.
                        model: tent.portNumbers === "" ? [] : tent.portNumbers.split(",")
                        delegate: ColumnLayout {
                            id: portItem
                            required property string modelData   // the port's number
                            readonly property var device: (tent.controller ? tent.controller.ports.find(p => String(p.port) === modelData) : undefined)
                                ?? {port: Number(modelData), name: "", online: false, speed: 0, mode: 0, onSpeed: -1, automation: false, automations: []}
                            // Mode 1 off, 2 on, 3 auto; others (timer, cycle, …) set in the app.
                            // While the port is set to ADVANCE (automations) in the AC Infinity app, the
                            // stored mode is stale (it stays "off"), so none is marked.
                            readonly property bool automation: device.automation === true
                            readonly property int modeIndex: !automation && device.mode >= 1 && device.mode <= 3 ? device.mode - 1 : -1
                            readonly property bool open: page.openPort === device.port
                            readonly property string name: device.name !== "" ? device.name : qsTr("Port %1").arg(device.port)
                            function toggle() { page.openPort = open ? 0 : device.port }
                            Layout.fillWidth: true
                            Layout.bottomMargin: open ? 12 : 4
                            spacing: 6

                            // The device in one line; a click opens its controls.
                            Rectangle {
                                objectName: "port:" + portItem.device.port
                                Layout.fillWidth: true
                                Layout.leftMargin: -8
                                Layout.rightMargin: -8
                                implicitHeight: 36
                                radius: Math.min(4, theme.radius)
                                color: portMouse.containsMouse || portItem.open ? win.tint(theme.foreground, 0.06) : "transparent"
                                border.width: activeFocus ? 2 : 0
                                border.color: theme.foreground
                                activeFocusOnTab: true
                                Keys.onSpacePressed: portItem.toggle()
                                Keys.onReturnPressed: portItem.toggle()
                                Keys.onEnterPressed: portItem.toggle()
                                Accessible.role: Accessible.Button
                                Accessible.name: portItem.name
                                Accessible.focusable: true
                                Accessible.onPressAction: portItem.toggle()
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 8
                                    spacing: 8
                                    PlainLabel { text: portItem.open ? "▾" : "▸"; color: theme.muted; Layout.preferredWidth: 12 }
                                    PlainLabel { Layout.fillWidth: true; elide: Text.ElideRight; font.weight: Font.Medium; text: portItem.name }
                                    // Current speed as ten small bars.
                                    Row {
                                        visible: portItem.device.online
                                        spacing: 2
                                        Repeater {
                                            model: 10
                                            delegate: Rectangle {
                                                required property int index
                                                width: 8; height: 8
                                                radius: 2
                                                color: index < portItem.device.speed ? theme.accent : win.tint(theme.foreground, 0.1)
                                            }
                                        }
                                    }
                                    PlainLabel {
                                        Layout.preferredWidth: portItem.device.online ? 18 : -1
                                        horizontalAlignment: Text.AlignRight
                                        color: portItem.device.online ? theme.foreground : theme.warning
                                        font.pixelSize: portItem.device.online ? 14 : 12
                                        text: portItem.device.online ? portItem.device.speed : qsTr("not connected")
                                    }
                                    PlainLabel {
                                        Layout.preferredWidth: 78
                                        horizontalAlignment: Text.AlignRight
                                        elide: Text.ElideRight
                                        color: theme.muted
                                        font.pixelSize: 12
                                        text: portItem.automation ? qsTr("Automation") : portItem.modeIndex >= 0 ? page.modeNames[portItem.modeIndex]
                                            : portItem.device.mode > 0 ? qsTr("Program") : ""
                                    }
                                }
                                MouseArea {
                                    id: portMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: { win.endTyping(); portItem.toggle() }
                                }
                            }

                            SmallText {
                                visible: portItem.open && portItem.device.online
                                text: qsTr("runs at %1 of 10").arg(portItem.device.speed)
                            }
                            StageChips {
                                objectName: "portMode:" + portItem.device.port
                                visible: portItem.open
                                Layout.fillWidth: true
                                names: page.modeNames
                                current: portItem.modeIndex
                                enabled: portItem.device.online && !portItem.automation
                                onPicked: index => acinfinity.setPort(tent.controller.id, portItem.device.port, index + 1, -1)
                            }

                            // The automations of the switched-on groups for this port: the one
                            // driving it now, marked, and below it the others once opened.
                            Repeater {
                                model: portItem.automation
                                       ? portItem.device.automations.slice().sort((a, b) => b.running - a.running) : []
                                delegate: PlainLabel {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    Layout.leftMargin: portItem.open ? 0 : 20
                                    visible: portItem.open || modelData.running
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 12
                                    font.weight: modelData.running && portItem.open ? Font.DemiBold : Font.Normal
                                    color: modelData.running && portItem.open ? theme.foreground : theme.muted
                                    text: (modelData.running ? "▶ " : "") + tent.automationText(modelData)
                                }
                            }

                            // Also while closed: nothing drives the device then.
                            SmallText {
                                objectName: "portIdle:" + portItem.modelData
                                Layout.leftMargin: portItem.open ? 0 : 20
                                visible: portItem.automation && portItem.device.online && portItem.device.automations.length === 0
                                color: theme.warning
                                text: qsTr("No automation group for this port is switched on.")
                            }
                            SmallText {
                                visible: portItem.open && portItem.automation
                                text: qsTr("Set to ADVANCE (automations) in the AC Infinity app. Pick a normal mode there to choose one here.")
                            }
                            SmallText {
                                visible: portItem.open && !portItem.automation && portItem.modeIndex < 0 && portItem.device.mode > 0
                                text: qsTr("Runs a program from the AC Infinity app (timer, cycle, schedule or VPD). Choosing above replaces it.")
                            }

                            RowLayout {
                                visible: portItem.open && portItem.modeIndex === 1 && portItem.device.onSpeed >= 0
                                Layout.fillWidth: true
                                spacing: 8
                                PlainLabel { text: qsTr("Speed when on"); Layout.fillWidth: true }
                                Button {
                                    text: "−"
                                    flat: true
                                    focusPolicy: Qt.TabFocus
                                    Accessible.name: qsTr("Lower the speed")
                                    enabled: portItem.device.onSpeed > 1
                                    onClicked: acinfinity.setPort(tent.controller.id, portItem.device.port, 2, portItem.device.onSpeed - 1)
                                }
                                PlainLabel { text: portItem.device.onSpeed; font.weight: Font.Medium; Layout.preferredWidth: 20; horizontalAlignment: Text.AlignHCenter }
                                Button {
                                    text: "+"
                                    flat: true
                                    focusPolicy: Qt.TabFocus
                                    Accessible.name: qsTr("Raise the speed")
                                    enabled: portItem.device.onSpeed < 10
                                    onClicked: acinfinity.setPort(tent.controller.id, portItem.device.port, 2, portItem.device.onSpeed + 1)
                                }
                            }
                        }
                    }

                    SmallText {
                        visible: page.notice !== ""
                        color: page.notice === qsTr("Sent to the controller.") ? theme.muted : theme.warning
                        text: page.notice
                    }
                }
            }

            // History
            Block {
                place: 2
                // Without devices it takes their column too.
                column: grid.count < 3 ? 0 : tent.portNumbers !== "" ? 2 : 1
                span: grid.count === 3 && tent.portNumbers !== "" ? 1 : Math.max(1, Math.min(2, grid.count))

                CardPanel {
                    spacing: 10

                    Heading { text: qsTr("HISTORY") }

                    HistoryPanel {
                        id: historyPanel
                        source: tent
                        figuresOpen: grid.count === 3
                    }
                    SmallText {
                        visible: history.canRecordInBackground && !history.backgroundRecording
                        text: qsTr("Readings and notices only come while this window is open: background recording is off (Setup).")
                    }
                }
            }
        }

        Item { implicitHeight: 8 }
    }
}
