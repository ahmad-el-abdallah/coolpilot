import QtQuick
import QtQuick.Layouts

// Rows of words under headings. `rows`: a list of rows, each a list of cells. A cell is a string, or
// { text, badge: tone } for a small label, { text, link: true } for a button (says `linked(row, column)`),
// { text, elide: true } for one line cut short, { text, mono: true } or { text, tone: "bad" } for how it is written.
ColumnLayout {
    id: table
    property var columns: []
    property var rows: []
    property var widths: []
    readonly property bool headed: columns.some(c => c !== "")            // relative widths of the columns, all 1 if not given
    signal linked(int row, int column)

    Layout.fillWidth: true
    spacing: 0
    GridLayout {
        Layout.fillWidth: true
        columns: Math.max(1, table.columns.length)
        columnSpacing: 12; rowSpacing: 0
        Repeater {
            model: table.columns.length
            delegate: Words {
                required property int index
                Layout.fillWidth: true
                Layout.preferredWidth: (table.widths[index] || 1) * 100
                Layout.minimumWidth: 0
                Layout.bottomMargin: 6
                visible: table.headed
                text: table.columns[index]; color: theme.dim; font.pixelSize: 12; font.weight: Font.DemiBold
            }
        }
        Repeater {
            model: table.rows.length * table.columns.length
            delegate: Item {
                id: cell
                required property int index
                readonly property int row: Math.floor(index / table.columns.length)
                readonly property int col: index % table.columns.length
                readonly property var c: { const v = table.rows[row][col]; return v === undefined || v === null ? "" : (typeof v === "object" ? v : { text: String(v) }) }
                Layout.fillWidth: true
                Layout.preferredWidth: (table.widths[col] || 1) * 100
                Layout.minimumWidth: 0
                Layout.alignment: Qt.AlignTop
                implicitHeight: (cell.c.elide ? 16 : cell.c.badge !== undefined ? 20 : cell.c.link ? 24 : words.implicitHeight) + 12
                Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: theme.line }
                Words {
                    id: words
                    visible: cell.c.badge === undefined && !cell.c.link && !cell.c.elide
                    anchors { left: parent.left; right: parent.right; top: parent.top; topMargin: 6 }
                    text: visible ? cell.c.text : ""
                    wrapMode: Text.Wrap; elide: Text.ElideNone
                    color: cell.c.tone === "bad" ? theme.bad : theme.foreground
                    font.pixelSize: 13
                    font.family: cell.c.mono ? monoFont : Qt.application.font.family
                }
                // Built only for the cells that need them: a table of 250 plain cells holds 250 texts and nothing else.
                Loader {
                    id: oneLineLoader
                    active: !!cell.c.elide
                    anchors { left: parent.left; right: parent.right; top: parent.top; topMargin: 6 }
                    sourceComponent: Words {
                        text: cell.c.text
                        wrapMode: Text.NoWrap; elide: Text.ElideRight
                        color: theme.foreground
                        font.pixelSize: 13
                        font.family: cell.c.mono ? monoFont : Qt.application.font.family
                    }
                }
                Loader {
                    active: cell.c.badge !== undefined
                    y: 6
                    sourceComponent: Badge { text: cell.c.text; tone: cell.c.badge || "" }
                }
                Loader {
                    active: !!cell.c.link
                    y: 3
                    sourceComponent: AppButton {
                        flat: true; implicitHeight: 24; leftPadding: 0; font.pixelSize: 13; font.weight: Font.Normal
                        ink: hovered ? theme.foreground : theme.accent
                        text: cell.c.text
                        onClicked: table.linked(cell.row, cell.col)
                    }
                }
            }
        }
    }
}
