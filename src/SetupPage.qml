import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// What is set once and then left alone: the grow and its strains, when to send
// a notice, the recording, and the connections.
ScrollView {
    id: page
    contentWidth: availableWidth

    property bool active: false
    property string exported: ""

    readonly property string title: qsTr("Setup")
    readonly property var helpRows: []
    readonly property bool hasAlerts: typeof alerts !== "undefined"

    // Goes to a card: "connections", or the first one.
    function reveal(card) { win.scrollTo(page, card === "connections" ? connections : null) }

    function exportTables() {
        const result = exporter.save()
        exported = result.ok ? qsTr("Saved in %1: %2").arg(result.folder).arg(result.files.join(", ")) : result.error
    }

    ColumnLayout {
        width: page.availableWidth
        spacing: 16

        TapHandler { onTapped: win.endTyping() }

        Columns {
            id: grid
            Layout.topMargin: 16
            room: page.availableWidth

            Block {

                GrowCard {}

                CardPanel {
                    spacing: 8
                    Heading { text: qsTr("STRAINS AND HARVEST") }
                    StrainList { Layout.fillWidth: true }
                }
            }

            Block {
                place: 1
                column: grid.count === 1 ? 0 : 1

                // When to send a notice
                CardPanel {
                    objectName: "alertsCard"
                    visible: page.hasAlerts
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        Heading { text: qsTr("NOTICES") }
                        Switch {
                            objectName: "alertsSwitch"
                            focusPolicy: Qt.TabFocus
                            Accessible.name: qsTr("Notices about the tent")
                            checked: page.hasAlerts && alerts.enabled
                            onToggled: alerts.enabled = checked
                        }
                    }
                    ColumnLayout {
                        visible: page.hasAlerts && alerts.enabled
                        Layout.fillWidth: true
                        spacing: 4
                        NumberField {
                            Layout.fillWidth: true
                            label: qsTr("Too warm above"); unit: "°C"; unitWidth: 24; decimals: 1; minimum: 0
                            value: page.hasAlerts ? alerts.tooWarm : 0
                            onEdited: value => alerts.tooWarm = value
                        }
                        NumberField {
                            Layout.fillWidth: true
                            label: qsTr("Too cold below"); unit: "°C"; unitWidth: 24; decimals: 1; minimum: -20
                            value: page.hasAlerts ? alerts.tooCold : 0
                            onEdited: value => alerts.tooCold = value
                        }
                        NumberField {
                            objectName: "tooHumid"
                            Layout.fillWidth: true
                            label: qsTr("Too humid above"); unit: "%"; unitWidth: 24; decimals: 0; minimum: 1
                            value: page.hasAlerts ? alerts.tooHumid : 0
                            onEdited: value => alerts.tooHumid = value
                        }
                    }
                    SmallText {
                        text: page.hasAlerts && alerts.enabled
                              ? qsTr("A notice comes after about a quarter of an hour outside these values, and when the controller is offline or no readings come for half an hour; once a day while it lasts.")
                              : qsTr("No notices about the air or missing readings. Watering notices have their own limits below.")
                    }

                    // Each soil sensor has its own limit, also without the switch.
                    PlainLabel {
                        visible: win.soilNumbers !== ""
                        Layout.topMargin: 6
                        text: qsTr("Tell me to water below (0 = never)")
                        font.weight: Font.Medium
                    }
                    Repeater {
                        model: win.soilNumbers === "" || !page.hasAlerts ? [] : win.soilNumbers.split(",")
                        delegate: ColumnLayout {
                            id: soilItem
                            required property string modelData   // the channel's number
                            readonly property var sensor: win.soilSensor(modelData)
                            Layout.fillWidth: true
                            spacing: 0
                            NumberField {
                                objectName: "soilBelow"
                                Layout.fillWidth: true
                                label: win.soilName(soilItem.modelData)
                                accessibleName: qsTr("Tell me to water below (0 = never)") + ", " + label
                                unit: "%"
                                unitWidth: 24
                                decimals: 0
                                minimum: 0
                                value: page.hasAlerts && alerts.soilBelow[soilItem.modelData] !== undefined
                                       ? alerts.soilBelow[soilItem.modelData] : 0
                                onEdited: value => alerts.setSoilBelow(Number(soilItem.modelData), value)
                            }
                            SmallText {
                                visible: soilItem.sensor === null
                                text: qsTr("Nothing comes from this sensor right now. 0 ends its notices.")
                            }
                            SmallText {
                                visible: soilItem.sensor !== null && soilItem.sensor.battery !== ""
                                font.pixelSize: 11
                                text: qsTr("Battery level %1 (as the gateway reports it)").arg(soilItem.sensor ? soilItem.sensor.battery : "")
                            }
                        }
                    }

                    SmallText {
                        visible: page.hasAlerts && history.canRecordInBackground && !history.backgroundRecording
                        color: theme.warning
                        text: qsTr("Only while this window is open: background recording is off.")
                    }
                    WarningBox { text: page.hasAlerts ? alerts.saveError : "" }
                }

                CardPanel {
                    spacing: 10

                    Heading { text: qsTr("RECORDING") }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: history.canRecordInBackground
                        PlainLabel {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("Also record while this window is closed")
                        }
                        Switch {
                            objectName: "backgroundSwitch"
                            focusPolicy: Qt.TabFocus
                            Accessible.name: qsTr("Also record while this window is closed")
                            checked: history.backgroundRecording
                            onToggled: history.setBackgroundRecording(checked)
                        }
                    }
                    WarningBox { text: history.error }
                    SmallText {
                        text: !history.canRecordInBackground
                              ? qsTr("Recorded every five minutes, also while another app is on screen; 30 days are kept on this device, and one line a day for good.")
                              : history.backgroundRecording
                              ? qsTr("A small background service records every five minutes and keeps 30 days on this computer, and one line a day for good.")
                              : qsTr("Recorded every five minutes while this window is open; 30 days are kept on this computer, and one line a day for good.")
                    }
                    ChipButton {
                        objectName: "exportButton"
                        visible: typeof exporter !== "undefined" && history.count > 0
                        Layout.alignment: Qt.AlignLeft
                        text: qsTr("Save as tables (CSV)")
                        onClicked: page.exportTables()
                    }
                    SmallText {
                        visible: page.exported !== ""
                        wrapMode: Text.WrapAnywhere
                        text: page.exported
                    }
                }
            }

            Block {
                place: 2
                column: grid.count - 1

                ConnectionsCard { id: connections }

                SmallText {
                    Layout.leftMargin: 4
                    font.pixelSize: 11
                    text: qsTr("Press ? for keyboard shortcuts")
                }
            }
        }

        Item { implicitHeight: 8 }
    }
}
