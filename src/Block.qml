import QtQuick
import QtQuick.Layouts

// Cards below each other, one block of a page's Columns.
ColumnLayout {
    property int place: 0
    property int column: 0
    property int span: 1
    property bool shown: true

    visible: shown
    x: column * (parent.cell + parent.gap)
    y: parent.tops[place] ?? 0
    width: span * parent.cell + (span - 1) * parent.gap
    spacing: 16
}
