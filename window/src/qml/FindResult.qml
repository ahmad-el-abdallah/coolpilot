import QtQuick
import QtQuick.Layouts
import "WipeText.js" as Wipe

// What a look into a disk image found: the summary, the files, and what the labels mean.
ColumnLayout {
    id: found
    property var f
    objectName: "found"
    Layout.fillWidth: true
    spacing: 6
    Words {
        visible: !!found.f && (found.f.total || 0) === 0
        text: "Nothing found by this scan. That does not mean nothing can be recovered: ext4 clears a deleted file's record, and a scan never sees what a different tool left."
        color: theme.dim; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true
    }
    Words { objectName: "found-summary"; visible: !!found.f && (found.f.total || 0) > 0; text: found.f ? Wipe.plural(found.f.total || 0, "deleted file") + ": " + Wipe.foundSummary(found.f) : ""; color: theme.foreground; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
    Repeater {
        model: found.f && found.f.files ? Math.min(200, found.f.files.length) : 0
        delegate: RowLayout {
            id: foundRow
        objectName: "found-row-" + index
            required property int index
            readonly property var file: found.f.files[index]
            Layout.fillWidth: true
            spacing: 12
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Words { text: Wipe.nameOf(foundRow.file.name); color: theme.foreground; font.weight: Font.DemiBold; Layout.fillWidth: true }
                Words { text: Wipe.folderOf(foundRow.file.name); color: theme.dim; font.pixelSize: 12; elide: Text.ElideMiddle; Layout.fillWidth: true }
            }
            Words { text: Wipe.size(foundRow.file.size); color: theme.dim }
            Badge { text: Wipe.FOUND_LABEL[foundRow.file.state]; tone: Wipe.FOUND_TONE[foundRow.file.state] }
        }
    }
    Words { visible: !!found.f && (found.f.truncated || (found.f.files ? found.f.files.length : 0) > 200); text: "There are more than are shown."; color: theme.dim }
    Words {
        text: "May still be there means its contents read back and nothing marks them as wiped. It is not a promise that they can be restored. Wiped is shown only for space that CoolPilot overwrote itself, which it marks; space overwritten by another tool looks like intact contents here. To wipe a deleted file, wipe the drive's free space. A name and size can stay in the filesystem's own records either way."
        color: theme.dim; font.pixelSize: 12; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true
    }
}
