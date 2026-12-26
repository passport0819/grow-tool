import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// A labelled number input that reads and writes numbers in the desktop
// language's format, and also accepts a dot as the decimal separator.
RowLayout {
    id: root
    spacing: 8

    property string label
    property string unit
    property string accessibleName: label
    property real value
    property int decimals: 2
    property real minimum: -Infinity
    property int unitWidth: 56
    // An empty field is an answer too: value is NaN then, and so is edited's.
    property bool optional: false
    // Taken over only when the typing ends, not with every key: for a value
    // that changes others on the way ("1" before "10").
    property bool late: false
    // Set by typing; only typed text is taken over, so merely visiting the
    // field cannot replace a precise value with its rounded display.
    property bool typed: false
    signal edited(real value)

    function parse(text) {
        const trimmed = text.trim()
        if (trimmed === "")
            return NaN
        // Without a comma, a dot is the decimal point, even where the desktop
        // language uses it to group thousands: "1.250" means 1.25, not 1250.
        if (trimmed.indexOf(".") >= 0 && trimmed.indexOf(",") < 0)
            return Number(trimmed)
        let number = NaN
        try { number = Number.fromLocaleString(Qt.locale(), trimmed) } catch (e) {}
        if (isNaN(number))
            number = Number(trimmed.replace(",", "."))
        return number
    }

    function display(v) {
        translator.language
        if (isNaN(v))
            return ""
        // Whole numbers show without decimals, others with as many as needed.
        const fixed = Number(v.toFixed(root.decimals))
        let digits = 0
        while (digits < root.decimals && Math.abs(fixed * Math.pow(10, digits) - Math.round(fixed * Math.pow(10, digits))) > 1e-9)
            ++digits
        // No thousands separator: "1.000" would read back as 1 in German,
        // where parse() takes a lone dot as the decimal point.
        return fixed.toFixed(digits).replace(".", Qt.locale().decimalPoint)
    }

    function commit() {
        if (root.optional && field.text.trim() === "") {
            root.edited(NaN)
            return
        }
        const number = parse(field.text)
        if (!isNaN(number) && isFinite(number) && number >= root.minimum)
            root.edited(number)
    }

    PlainLabel { text: root.label; Layout.fillWidth: true; wrapMode: Text.Wrap }

    TextField {
        id: field
        objectName: "input"
        Accessible.name: root.accessibleName
        Layout.preferredWidth: 96
        Layout.preferredHeight: 40
        horizontalAlignment: TextInput.AlignRight
        inputMethodHints: Qt.ImhFormattedNumbersOnly
        selectByMouse: true
        topPadding: 6
        bottomPadding: 6
        onTextEdited: {
            root.typed = true
            if (!root.late)
                root.commit()
        }
        onEditingFinished: {
            // What was typed went out with each keystroke; sending it again
            // here could write over a value that changed in the meantime.
            if (root.late && root.typed)
                root.commit()
            root.typed = false
            text = root.display(root.value)
        }
        // Enter and Escape end typing: focus goes back to the window, so the
        // cursor stops blinking and the keyboard shortcuts work again.
        Keys.onReturnPressed: win.endTyping()
        Keys.onEnterPressed: win.endTyping()
        Keys.onEscapePressed: win.endTyping()
        Material.containerStyle: Material.Outlined

        // While typing, the text stays as typed; afterwards it follows the value.
        // RestoreNone: on focus the shown number stays in the field instead
        // of the field going back to its empty initial text.
        Binding on text {
            when: !field.activeFocus
            value: root.display(root.value)
            restoreMode: Binding.RestoreNone
        }
    }

    PlainLabel { text: root.unit; color: theme.muted; Layout.preferredWidth: root.unitWidth }
}
