import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A time of day in minutes after midnight, typed as 20:30, 20.30 or 20.
TextField {
    id: root
    property int minutes: 0
    signal edited(int minutes)

    readonly property string shown: Math.floor(minutes / 60) + ":" + String(minutes % 60).padStart(2, "0")
    // -1 for what is no time.
    function parse(text) {
        const parts = /^\s*(\d{1,2})(?:[:.](\d{2}))?\s*$/.exec(text)
        const at = parts ? Number(parts[1]) * 60 + Number(parts[2] ?? 0) : -1
        return parts && Number(parts[1]) < 24 && Number(parts[2] ?? 0) < 60 ? at : -1
    }

    Layout.preferredWidth: 96
    Layout.preferredHeight: 40
    horizontalAlignment: TextInput.AlignRight
    selectByMouse: true
    topPadding: 6
    bottomPadding: 6
    Material.containerStyle: Material.Outlined
    onEditingFinished: {
        // What cannot be read leaves the old time.
        const typed = parse(text)
        if (typed >= 0)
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
