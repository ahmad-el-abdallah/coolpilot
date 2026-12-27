import QtQuick
import QtQuick.Layouts
import "WipeText.js" as Wipe

// One thing on the wipe list: the promise before the wipe, what became of it after
// (frontend/src/features/wipe-files/WipeItemRow.tsx).
ColumnLayout {
    id: row
    property var it
    property var result
    property bool done: false
    property bool editable: false
    property bool showHidden: false
    signal removeRequested()

    readonly property string level: it.scanning ? "scanning" : done ? Wipe.outcome(it, result) : (it.verdict || "blocked")
    readonly property string label: it.scanning ? "Checking…" : done ? Wipe.OUTCOME_LABEL[level] : (it.label || "")
    readonly property string reason: it.scanning ? "" : done ? Wipe.resultReason(it, result) : (it.detail || "")
    readonly property var lines: {
        const l = done ? (result ? Wipe.problemLines(result) : []) : Wipe.itemWarnings(it)
        if (done && result && result.record === "removed")
            l.push(result.recordLevel === "wiped" ? "Its trash record, which said where it came from, is wiped too."
                   : "Its trash record (where it came from) was removed with it, but as a small file it may be recoverable until the free space is wiped.")
        if (done && result && result.record === "kept") l.push("Its trash record is still there, because the item is.")
        if (done && result && result.record === "failed") l.push("Its trash record (where it came from) could not be wiped and is still in the trash's info folder.")
        return l
    }
    readonly property var hiddenPaths: !done && it.type === "folder" ? (it.hiddenPaths || []) : []

    Layout.fillWidth: true
    spacing: 4
    RowLayout {
        Layout.fillWidth: true
        spacing: 12
        Badge { text: row.label; tone: Wipe.OUTCOME_TONE[row.level] || ""; Layout.alignment: Qt.AlignTop; Layout.preferredWidth: 110 }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: 3
            spacing: 0
            Words { text: Wipe.nameOf(row.it.path); color: theme.foreground; font.weight: Font.DemiBold; Layout.fillWidth: true }
            Words { text: Wipe.folderOf(row.it.path); color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true; elide: Text.ElideMiddle }
        }
        Words { text: Wipe.itemDetails(row.it); color: theme.dim; font.pixelSize: 12; Layout.preferredWidth: 1; Layout.fillWidth: true; horizontalAlignment: Text.AlignRight }
        IconButton { visible: row.editable; objectName: "remove-item"; glyph: "close"; hint: "Take it off the list; the file is left alone"; onClicked: row.removeRequested() }
    }
    Words { visible: row.reason !== ""; text: row.reason; color: theme.dim; font.pixelSize: 12; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true; Layout.leftMargin: 122 }
    Repeater {
        model: row.lines.length
        delegate: Words {
            required property int index
            text: row.lines[index]; color: theme.warning; font.pixelSize: 12
            wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true; Layout.leftMargin: 122
        }
    }
    AppButton {
        visible: row.hiddenPaths.length > 0
        flat: true; implicitHeight: 22; leftPadding: 0; font.pixelSize: 12; font.weight: Font.Normal; Layout.leftMargin: 122
        ink: hovered ? theme.foreground : theme.accent
        text: (row.showHidden ? "Hide the " : "Show the ") + Wipe.plural(row.it.hidden || 0, "hidden file") + " that will be wiped too"
        onClicked: row.showHidden = !row.showHidden
    }
    Repeater {
        model: row.showHidden ? row.hiddenPaths.length : 0
        delegate: Words { required property int index; text: row.hiddenPaths[index]; color: theme.dim; font.pixelSize: 12; font.family: monoFont; Layout.fillWidth: true; Layout.leftMargin: 134; elide: Text.ElideMiddle }
    }
    Words {
        visible: row.showHidden && (row.it.hidden || 0) > row.hiddenPaths.length
        text: "and " + ((row.it.hidden || 0) - row.hiddenPaths.length) + " more"; color: theme.dim; font.pixelSize: 12; Layout.leftMargin: 134
    }
    Rectangle { Layout.fillWidth: true; height: 1; color: theme.line; Layout.topMargin: 6 }
}
