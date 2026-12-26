import QtQuick
import QtQuick.Layouts

// The Blocks of a page beside each other as far as the window has room: one,
// two or three columns. Each block says, by `count`, in which column it
// stands, how many it spans, and as which one it is set; it goes right below
// what is set above it. (A GridLayout would align the columns' blocks in rows
// and leave holes.)
Item {
    id: root
    // The page's width, not this item's own, which follows from it.
    property real room: 0
    property int most: 3
    // No column is wider than this: a line of text must stay readable.
    property int widest: 680
    readonly property int count: Math.min(most, room < 700 ? 1 : room < 1400 ? 2 : 3)
    readonly property int gap: 16
    readonly property real cell: (width - gap * (count - 1)) / count

    // Where each block begins, by its `place`, and at last where all of them end.
    readonly property var tops: {
        const ends = [0, 0, 0], out = []
        const blocks = Array.from(children).filter(c => c.place !== undefined).sort((a, b) => a.place - b.place)
        for (const block of blocks) {
            const taken = ends.slice(block.column, block.column + block.span)
            out[block.place] = Math.max(...taken)
            if (block.shown && block.implicitHeight > 0)
                for (let i = block.column; i < block.column + block.span; ++i)
                    ends[i] = out[block.place] + block.implicitHeight + gap
        }
        out.end = Math.max(0, Math.max(...ends) - gap)
        return out
    }

    implicitHeight: tops.end
    Layout.fillWidth: true
    Layout.maximumWidth: count * widest + (count - 1) * gap
    Layout.leftMargin: 16
    Layout.rightMargin: 16
}
