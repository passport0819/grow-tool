import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The watering water mixer: tap water, RO water and Epsom salt to a target EC
// and Ca:Mg ratio.
ScrollView {
    id: page
    contentWidth: availableWidth

    // Only the visible page reacts to its keyboard shortcuts.
    property bool active: true
    // Used with fingers, on the phone.
    property bool touch: false
    property alias waterOpen: water.open
    property string copiedNote: ""

    readonly property string title: qsTr("Watering Mixer")
    readonly property var helpRows: [
        ["↑ ↓", qsTr("Target EC ±10 (with Shift ±50)")],
        ["← →", qsTr("Ca : Mg ±0.1 (with Shift ±1)")],
        ["+ −", qsTr("Amount ±0.5 l")],
        ["W", qsTr("Show or hide your water and salts")],
        ["R", qsTr("Round the amounts for easy measuring")],
        ["C", qsTr("Copy the recipe")]
    ]

    function clamp(value, low, high) { return Math.max(low, Math.min(high, value)) }
    function setEc(value) { mixer.targetEc = clamp(Math.round(value / 10) * 10, 100, 800) }
    function setRatio(value) { mixer.ratio = clamp(Math.round(value * 10) / 10, 1, 12) }
    function setVolume(value) { mixer.volume = Math.round(value * 10) / 10 }

    readonly property var warnings: {
        const list = []
        if (!mixer.valid)
            list.push(qsTr("These water and salt values don't give a usable mix. Check them under “Your water and salts”."))
        if (mixer.belowRo)
            list.push(qsTr("This EC is not above your RO water's. Pick a higher target EC."))
        if (mixer.aboveTap)
            list.push(qsTr("This ratio can't reach that EC without more salt than needed. The recipe uses tap water only; the EC stays below the target."))
        if (mixer.gypsumUndissolved)
            list.push(qsTr("That much gypsum won't dissolve (at most about 2 g per litre)."))
        return list
    }

    // The achieved values: the sliders rest on these, not on the wishes.
    readonly property real shownEc: mixer.rounded ? mixer.ecEstimate : mixer.targetEc
    readonly property real shownRatio: mixer.rounded ? mixer.mixRatio : mixer.ratio
    function change(wish, shown, digits) {
        const from = win.fmt(wish, digits), to = win.fmt(shown, digits)
        // On a phone there is no room for both; the note below tells the rest.
        return from === to || page.touch ? to : from + " → " + to
    }

    // What rounding changed, against the exact recipe.
    readonly property string roundingNote: {
        if (!mixer.roundAmounts || !mixer.valid)
            return ""
        if (!mixer.rounded)
            return qsTr("No round amounts close enough to your targets. These are the exact ones.")
        return qsTr("Rounded: %1 l instead of %2 l · EC %3 instead of %4 · Ca : Mg %5 instead of %6")
            .arg(win.fmt(mixer.totalLitres, 1)).arg(win.fmt(mixer.volume, 1))
            .arg(win.fmt(mixer.ecEstimate, 0)).arg(win.fmt(mixer.exactEc, 0))
            .arg(win.fmt(mixer.mixRatio, 2)).arg(win.fmt(mixer.ratio, 2))
    }

    function recipeText() {
        const lines = [qsTr("Recipe for %1 l at %2 µS/cm, Ca : Mg %3 : 1")
                           .arg(win.fmt(mixer.rounded ? mixer.totalLitres : mixer.volume, 1))
                           .arg(win.fmt(mixer.rounded ? mixer.ecEstimate : mixer.targetEc, 0))
                           .arg(win.fmt(mixer.rounded ? mixer.mixRatio : mixer.ratio, 1)),
                       qsTr("Tap water") + ": " + win.fmt(mixer.tapLitres, 2) + " l",
                       qsTr("RO water") + ": " + win.fmt(mixer.roLitres, 2) + " l"]
        if (mixer.epsomGrams > 0)
            lines.push(qsTr("Epsom salt") + ": " + win.fmt(mixer.epsomGrams, 2) + " g")
        if (mixer.gypsumGrams > 0)
            lines.push(qsTr("Brewing gypsum") + ": " + win.fmt(mixer.gypsumGrams, 2) + " g")
        lines.push(qsTr("EC estimated") + ": " + win.fmt(mixer.ecEstimate, 0) + " µS/cm")
        return lines.concat(page.warnings).join("\n")
    }

    function copy() { mixer.copyToClipboard(page.recipeText()); page.copiedNote = qsTr("Recipe copied"); copiedTimer.restart() }

    Shortcut { sequence: "Up"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setEc(mixer.targetEc + 10) }
    Shortcut { sequence: "Down"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setEc(mixer.targetEc - 10) }
    Shortcut { sequence: "Shift+Up"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setEc(mixer.targetEc + 50) }
    Shortcut { sequence: "Shift+Down"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setEc(mixer.targetEc - 50) }
    Shortcut { sequence: "Right"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setRatio(mixer.ratio + 0.1) }
    Shortcut { sequence: "Left"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setRatio(mixer.ratio - 0.1) }
    Shortcut { sequence: "Shift+Right"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setRatio(mixer.ratio + 1) }
    Shortcut { sequence: "Shift+Left"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setRatio(mixer.ratio - 1) }
    Shortcut { sequences: ["+", "="]; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setVolume(mixer.volume + 0.5) }
    Shortcut { sequence: "-"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.setVolume(mixer.volume - 0.5) }
    Shortcut { sequence: "W"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: page.waterOpen = !page.waterOpen }
    Shortcut { sequence: "R"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut; onActivated: mixer.roundAmounts = !mixer.roundAmounts }
    Shortcut { sequence: "C"; enabled: page.active && !win.typing; context: Qt.ApplicationShortcut
        onActivated: page.copy() }

    Timer { id: copiedTimer; interval: 1800; onTriggered: page.copiedNote = "" }

    ColumnLayout {
        width: page.availableWidth
        spacing: 16

        TapHandler { onTapped: win.endTyping() }

        Columns {
            id: grid
            Layout.topMargin: 16
            room: page.availableWidth
            most: 2

            Block {
                WarningBox { text: mixer.saveError }

                CardPanel {
                    spacing: 20

                    TargetSlider {
                        Layout.fillWidth: true
                        label: qsTr("Target EC")
                        objectName: "ec"
                        valueText: page.change(mixer.targetEc, page.shownEc, 0) + " µS/cm"
                        inBand: page.shownEc >= 200 && page.shownEc <= 400
                        from: 100; to: 800; stepSize: 10
                        value: mixer.targetEc
                        shown: page.shownEc
                        bandFrom: 200; bandTo: 400
                        scaleStart: "100"
                        scaleEnd: "800 µS/cm"
                        onMoved: value => page.setEc(value)
                    }

                    TargetSlider {
                        Layout.fillWidth: true
                        label: qsTr("Ca : Mg (by weight)")
                        objectName: "ratio"
                        valueText: page.change(mixer.ratio, page.shownRatio, mixer.rounded ? 2 : 1) + " : 1"
                        inBand: page.shownRatio >= 2 && page.shownRatio <= 3.5
                        from: 1; to: 12; stepSize: 0.1
                        value: mixer.ratio
                        shown: page.shownRatio
                        bandFrom: 2; bandTo: 3.5; tickAt: 2.7
                        scaleStart: "1 : 1"
                        scaleMiddle: mixer.tapRatioFinite ? qsTr("Tap water %1 : 1").arg(win.fmt(mixer.tapRatio, 1)) : ""
                        scaleEnd: "12 : 1"
                        onMoved: value => page.setRatio(value)
                    }

                    NumberField {
                        Layout.fillWidth: true
                        label: qsTr("Amount")
                        unit: "l"
                        value: mixer.volume
                        decimals: 1
                        minimum: 0.1
                        onEdited: value => mixer.volume = value
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: -14
                        spacing: 0
                        WishSlider {
                            objectName: "volumeSlider"
                            Layout.fillWidth: true
                            from: 0
                            to: mixer.maxVolume
                            stepSize: 0.5
                            wish: mixer.volume
                            shown: mixer.rounded ? mixer.totalLitres : mixer.volume
                            onPicked: value => page.setVolume(value)
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            PlainLabel { text: "0"; color: theme.muted; font.pixelSize: 11 }
                            PlainLabel {
                                text: mixer.rounded ? page.change(mixer.volume, mixer.totalLitres, 1) + " l" : ""
                                color: theme.accent
                                font.pixelSize: 13
                                horizontalAlignment: Text.AlignHCenter
                                Layout.fillWidth: true
                            }
                            PlainLabel { text: win.fmt(mixer.maxVolume, 0) + " l"; color: theme.muted; font.pixelSize: 11 }
                        }
                    }
                }
            }

            Block {
                place: 1
                column: grid.count - 1

                CardPanel {
                    color: Qt.tint(theme.surface, win.tint(theme.accent, 0.12))
                    border.width: 0
                    spacing: 12

                    RowLayout {
                        Layout.fillWidth: true
                        Heading { text: qsTr("RECIPE") }
                        PlainLabel { text: page.copiedNote; color: theme.accent; font.pixelSize: 12 }
                        Rectangle {
                            id: roundChip
                            objectName: "roundChip"
                            implicitWidth: roundLabel.implicitWidth + 24
                            implicitHeight: roundLabel.implicitHeight + (page.touch ? 24 : 16)
                            radius: Math.min(6, theme.radius)
                            color: mixer.roundAmounts ? theme.accent
                                 : roundMouse.containsMouse ? win.tint(theme.foreground, 0.12)
                                 : win.tint(theme.foreground, 0.06)
                            PlainLabel {
                                id: roundLabel
                                anchors.centerIn: parent
                                text: qsTr("Round amounts")
                                color: mixer.roundAmounts ? theme.accentForeground : theme.foreground
                            }
                            MouseArea {
                                id: roundMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: { win.endTyping(); mixer.roundAmounts = !mixer.roundAmounts }
                            }
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 16
                        rowSpacing: 6

                        PlainLabel { text: qsTr("Tap water"); Layout.fillWidth: true }
                        PlainLabel { text: win.fmt(mixer.tapLitres, 2) + " l"; font.pixelSize: 22; Layout.alignment: Qt.AlignRight }

                        PlainLabel { text: qsTr("RO water"); Layout.fillWidth: true }
                        PlainLabel { text: win.fmt(mixer.roLitres, 2) + " l"; font.pixelSize: 22; Layout.alignment: Qt.AlignRight }

                        PlainLabel { visible: mixer.epsomGrams > 0; text: qsTr("Epsom salt"); Layout.fillWidth: true }
                        PlainLabel { visible: mixer.epsomGrams > 0; text: win.fmt(mixer.epsomGrams, 2) + " g"; font.pixelSize: 22; Layout.alignment: Qt.AlignRight }
                        PlainLabel {
                            visible: mixer.epsomGrams > 0
                            Layout.columnSpan: 2
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.muted
                            font.pixelSize: 13
                            // The stock solution's own water replaces part of the RO
                            // water, so the total stays at the chosen amount.
                            readonly property real roWithStock: mixer.roLitres - mixer.stockMl / 1000
                            text: mixer.stockGPerL <= 0
                                  ? qsTr("%1 mg per litre").arg(win.fmt(mixer.epsomMgPerLitre, 0))
                                  : roWithStock >= 0
                                    ? qsTr("or %1 ml stock solution (%2 g/l) with %3 l RO water instead · %4 mg per litre")
                                          .arg(win.fmt(mixer.stockMl, 1)).arg(win.fmt(mixer.stockGPerL, 0))
                                          .arg(win.fmt(roWithStock, 2)).arg(win.fmt(mixer.epsomMgPerLitre, 0))
                                    : qsTr("or %1 ml stock solution (%2 g/l), but that is more than the RO water: use a stronger stock solution · %3 mg per litre")
                                          .arg(win.fmt(mixer.stockMl, 1)).arg(win.fmt(mixer.stockGPerL, 0)).arg(win.fmt(mixer.epsomMgPerLitre, 0))
                        }

                        PlainLabel { visible: mixer.gypsumGrams > 0; text: qsTr("Brewing gypsum"); Layout.fillWidth: true }
                        PlainLabel { visible: mixer.gypsumGrams > 0; text: win.fmt(mixer.gypsumGrams, 2) + " g"; font.pixelSize: 22; Layout.alignment: Qt.AlignRight }
                        PlainLabel {
                            visible: mixer.gypsumGrams > 0
                            Layout.columnSpan: 2
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.muted
                            font.pixelSize: 13
                            text: qsTr("%1 mg per litre · dissolves slowly, stir it into a little water first").arg(win.fmt(mixer.gypsumMgPerLitre, 0))
                        }
                    }

                    PlainLabel {
                        objectName: "roundingNote"
                        visible: text !== ""
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.muted
                        font.pixelSize: 13
                        text: page.roundingNote
                    }

                    WarningBox { text: page.warnings.join(" ") }

                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.tint(theme.foreground, 0.12) }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 3
                        columnSpacing: 8
                        rowSpacing: 0
                        uniformCellWidths: true
                        PlainLabel { text: qsTr("Calcium"); color: theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                        PlainLabel { text: qsTr("Magnesium"); color: theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                        PlainLabel { text: qsTr("EC estimated"); color: theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                        PlainLabel { text: win.fmt(mixer.calcium, 0) + " mg/l"; font.weight: Font.Medium }
                        PlainLabel { text: win.fmt(mixer.magnesium, 1) + " mg/l"; font.weight: Font.Medium }
                        PlainLabel { text: win.fmt(mixer.ecEstimate, 0) + " µS/cm"; font.weight: Font.Medium }
                    }

                    ChipButton {
                        objectName: "copyRecipe"
                        implicitHeight: page.touch ? 44 : 32
                        Layout.alignment: Qt.AlignLeft
                        text: page.copiedNote !== "" ? page.copiedNote : qsTr("Copy the recipe")
                        onClicked: { win.endTyping(); page.copy() }
                    }
                }
            }

            Block {
                place: 2

                CardPanel {
                    spacing: 8

                    Fold {
                        id: water
                        objectName: "waterFold"
                        title: qsTr("Your water and salts")

                        // Water reports give calcium and magnesium in mmol/l or in
                        // mg/l; the settings always keep mmol/l.
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            PlainLabel { text: qsTr("Calcium and magnesium in"); Layout.fillWidth: true; wrapMode: Text.Wrap }
                            Repeater {
                                model: ["mmol/l", "mg/l"]
                                delegate: Rectangle {
                                    id: unitChip
                                    required property int index
                                    required property string modelData
                                    readonly property bool selected: mixer.massUnits === (index === 1)
                                    implicitWidth: unitLabel.implicitWidth + 20
                                    implicitHeight: unitLabel.implicitHeight + (page.touch ? 24 : 10)
                                    radius: Math.min(6, theme.radius)
                                    color: selected ? theme.accent
                                         : unitMouse.containsMouse ? win.tint(theme.foreground, 0.08)
                                         : win.tint(theme.foreground, 0.04)
                                    PlainLabel {
                                        id: unitLabel
                                        anchors.centerIn: parent
                                        text: unitChip.modelData
                                        color: unitChip.selected ? theme.accentForeground : theme.foreground
                                    }
                                    MouseArea {
                                        id: unitMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: { win.endTyping(); mixer.massUnits = unitChip.index === 1 }
                                    }
                                }
                            }
                        }

                        NumberField {
                            Layout.fillWidth: true
                            label: qsTr("Tap water calcium")
                            unit: mixer.massUnits ? "mg/l" : "mmol/l"
                            decimals: mixer.massUnits ? 1 : 2
                            value: mixer.massUnits ? mixer.tapCa * mixer.caMolarMass : mixer.tapCa
                            minimum: 0
                            onEdited: value => mixer.tapCa = mixer.massUnits ? value / mixer.caMolarMass : value
                        }
                        NumberField {
                            Layout.fillWidth: true
                            label: qsTr("Tap water magnesium")
                            unit: mixer.massUnits ? "mg/l" : "mmol/l"
                            decimals: mixer.massUnits ? 1 : 2
                            value: mixer.massUnits ? mixer.tapMg * mixer.mgMolarMass : mixer.tapMg
                            minimum: 0
                            onEdited: value => mixer.tapMg = mixer.massUnits ? value / mixer.mgMolarMass : value
                        }
                        NumberField { Layout.fillWidth: true; label: qsTr("Tap water EC"); unit: "µS/cm"; value: mixer.tapEc; decimals: 0; minimum: 0; onEdited: value => mixer.tapEc = value }
                        NumberField { Layout.fillWidth: true; label: qsTr("RO water EC"); unit: "µS/cm"; value: mixer.roEc; decimals: 0; minimum: 0; onEdited: value => mixer.roEc = value }
                        NumberField { Layout.fillWidth: true; label: qsTr("Epsom salt magnesium"); unit: "%"; value: mixer.epsomMgPercent; minimum: 0; onEdited: value => mixer.epsomMgPercent = value }
                        NumberField { Layout.fillWidth: true; label: qsTr("Epsom salt EC at 1 g/l"); unit: "µS/cm"; value: mixer.epsomEc; decimals: 0; minimum: 0; onEdited: value => mixer.epsomEc = value }
                        NumberField { Layout.fillWidth: true; label: qsTr("Epsom salt stock solution"); unit: "g/l"; value: mixer.stockGPerL; decimals: 0; minimum: 0; onEdited: value => mixer.stockGPerL = value }

                        RowLayout {
                            Layout.alignment: Qt.AlignRight
                            Button {
                                objectName: "undoResetButton"
                                visible: mixer.canUndoReset
                                flat: true
                                focusPolicy: Qt.NoFocus
                                text: qsTr("Undo: my values back")
                                onClicked: mixer.undoResetWater()
                            }
                            Button {
                                objectName: "resetWaterButton"
                                flat: true
                                focusPolicy: Qt.NoFocus
                                text: qsTr("Reset to defaults")
                                onClicked: mixer.resetWater()
                            }
                        }
                    }
                    Sources {
                        objectName: "waterSources"
                        lines: [
                    qsTr("Tap water, RO water and Epsom salt for living soil. No fertiliser, no pH adjustment."),
                    qsTr("The EC is an estimate. Measure the finished mix the first few times and enter differing values above. Brewing gypsum only shows up when you want more calcium per magnesium than your tap water already brings."),
                    qsTr("Epsom salt 9.65 % Mg according to the <a href=\"https://www.myagrar.de/pub/media/MyAGRAR/documents/60880-00/Technisches_Merkblatt_Epso_Top_2024-01-30.pdf\">EPSO Top data sheet</a>; EC 0.73 mS/cm at 1 g/l according to a <a href=\"https://cdn.shopify.com/s/files/1/0604/8697/5686/files/sulfato-de-magnesio-soluble-heptahidratado.pdf\">retailer data sheet</a> (not cross-checked). Gypsum 23.3 % Ca by stoichiometry; its EC of about 1150 µS/cm per g/l is estimated."),
                    qsTr("EC 200–400 µS/cm according to <a href=\"https://issuu.com/cannatalk/docs/us-cannatalk-40-issuu\">CANNAtalk 40</a> (manufacturer, for hydro water)."),
                    qsTr("Ca : Mg 2–3.5 : 1 by weight: Bugbee gives Ca 80 and Mg 30 ppm for cannabis (forum post), the Utah hydro solution has Ca 60 and Mg 19 ppm (<a href=\"https://digitalcommons.usu.edu/cgi/viewcontent.cgi?article=1001&context=cpl_nutrients\">Utah State</a>), and grower practice is 2–3 : 1. The earlier band 1.7–2.5 : 1 came from <a href=\"https://www.cannabisbusinesstimes.com/containers-growing-media/growing-media-for-cannabis-cultivation/article/15696990/balancing-the-nutrient-equation\">Cannabis Business Times</a> (poinsettias) and Whipker (NC State, second hand); another NC State source gave 5 : 1 in ppm, also unchecked."),
                    qsTr("Mind the units: a ratio in equivalents is about 1.65 times the ratio by weight. In soil, base saturation of Ca 65–75 % and Mg 10–20 % applies (Albrecht, general farming guide values; the benefit of the ratio is disputed); soil scientists advise sufficient levels rather than ratios (<a href=\"https://extension.soils.wisc.edu/?p=2065\">UW-Madison</a>)."),
                    qsTr("Magnesium: a hydro study by the Bernstein group names 35–70 mg/l as optimal (from an abstract, not for living soil, where the soil supplies some). None of these sources could be checked in full text.")
                        ]
                    }
                }
            }
        }

        Item { implicitHeight: 8 }
    }
}
