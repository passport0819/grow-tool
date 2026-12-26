import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A day up to today (or later, with ahead), typed as the desktop language writes it. date and
// edited() use yyyy-MM-dd, or "" for none.
TextField {
    id: root
    property string date
    property bool ahead: false
    signal edited(string date)

    // Day, month and year without leading zeros, as Climate::dateFrom reads it.
    readonly property string shown: date === "" ? "" : Number(date.slice(8)) + "." + Number(date.slice(5, 7)) + "." + date.slice(0, 4)

    Layout.preferredWidth: 160
    Layout.preferredHeight: 40
    horizontalAlignment: TextInput.AlignRight
    // Only while it is empty: above a date it would be one more text to read.
    placeholderText: text === "" && !activeFocus ? qsTr("e.g. 1.3.2026") : ""
    selectByMouse: true
    topPadding: 6
    bottomPadding: 6
    Material.containerStyle: Material.Outlined
    onEditingFinished: {
        // A date that cannot be read leaves the old one.
        const typed = climate.dateFrom(text, root.ahead)
        if (typed !== "" || text.trim() === "")
            root.edited(typed)
        text = shown
    }
    Keys.onReturnPressed: win.endTyping()
    Keys.onEnterPressed: win.endTyping()
    Keys.onEscapePressed: { text = shown; win.endTyping() }
    Binding on text {
        when: !root.activeFocus
        value: root.shown
        restoreMode: Binding.RestoreNone
    }
}
