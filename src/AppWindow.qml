import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// What the desktop's window and the phone's have in common: the look, and
// what the parts of the pages ask their window for, which they call win.
ApplicationWindow {
    id: root
    color: theme.background
    font.family: theme.font !== "" ? theme.font : Qt.application.font.family

    Material.theme: theme.dark ? Material.Dark : Material.Light
    Material.accent: theme.accent
    Material.foreground: theme.foreground
    Material.background: theme.background
    Material.roundedScale: theme.radius

    function tint(color, alpha) {
        const c = Qt.color(color)
        return Qt.rgba(c.r, c.g, c.b, alpha)
    }

    // yyyy-MM-dd as d.M.yyyy, and how many days from today it is.
    function dayText(iso) { return iso === "" ? "" : Number(iso.slice(8)) + "." + Number(iso.slice(5, 7)) + "." + iso.slice(0, 4) }
    function daysUntil(iso) {
        if (iso === "")
            return 0
        const now = new Date()
        return Math.round((Date.UTC(iso.slice(0, 4), iso.slice(5, 7) - 1, iso.slice(8))
                           - Date.UTC(now.getFullYear(), now.getMonth(), now.getDate())) / 86400000)
    }

    // Numbers follow the desktop language's separators; reading
    // translator.language makes bindings re-render on a language switch.
    function fmt(value, decimals) {
        translator.language
        return Number(value).toLocaleString(Qt.locale(), 'f', decimals)
    }

    // The soil channels to show, "1,2": those the gateway reports, and those
    // that have a limit but no sensor any more, so that it can be taken away.
    // A string, as it stays the same when only a reading changes: the fields
    // are not made anew then, and typing is not cut off.
    readonly property string soilNumbers: {
        const numbers = ecowitt.channels.map(c => String(c.channel))
        const watched = typeof alerts !== "undefined" ? Object.keys(alerts.soilBelow) : []
        return numbers.concat(watched.filter(n => numbers.indexOf(n) < 0)).join(",")
    }
    function soilSensor(number) { return ecowitt.channels.find(c => String(c.channel) === number) || null }
    function soilName(number) {
        const sensor = soilSensor(number)
        return sensor && sensor.name !== "" ? sensor.name : qsTr("Channel %1").arg(number)
    }

    // Scrolls a page so that an item of it stands at the top. Called later, as
    // a page that was hidden is laid out only once it shows.
    function scrollTo(view, item) {
        Qt.callLater(() => {
            const flick = view.contentItem
            const y = item ? item.mapToItem(flick.contentItem, 0, 0).y - 16 : 0
            flick.contentY = Math.max(0, Math.min(y, flick.contentHeight - flick.height))
        })
    }

    // Ends typing in a number field: the keys go to an empty item, so the
    // cursor stops blinking and the window's shortcuts work again. Focusing
    // the content item is not enough; as a focus scope it hands the focus
    // straight back to the field.
    function endTyping() { keySink.forceActiveFocus() }

    // Shortcuts stay off while a number field is being typed into, so letters
    // and arrows go to the field.
    readonly property bool typing: activeFocusItem !== null && activeFocusItem.hasOwnProperty("cursorPosition")

    Item { id: keySink; focus: true }
}
