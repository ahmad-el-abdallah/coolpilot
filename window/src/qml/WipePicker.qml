import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "WipeText.js" as Wipe

// Choose files and folders on this computer. The service lists the folders (frontend/src/features/wipe-files/WipePicker.tsx).
Sheet {
    id: picker
    property var listing: null
    property string error: ""
    property var picked: []
    property bool hidden: false
    signal chosen(var paths)
    sheetWidth: 760
    title: "Choose what to wipe"

    readonly property var shown: listing ? listing.entries.filter(e => hidden || !e.hidden) : []
    readonly property var places: listing ? [["Home", listing.home], ["Downloads", listing.home + "/Downloads"], ["Documents", listing.home + "/Documents"],
                                              ["Desktop", listing.home + "/Desktop"], ["Computer", "/"], ["Drives", "/run/media"]] : []

    function browse(path) {
        client.call(picker, "GET", "/wipe-files/browse?path=" + encodeURIComponent(path), null, (l, error) => {
            if (error !== "") { picker.error = error; return }
            picker.listing = l; picker.error = ""; pathField.text = l.path
        })
    }
    function join(name) { return (listing.path === "/" ? "" : listing.path) + "/" + name }
    function toggle(p) { picked = picked.indexOf(p) >= 0 ? picked.filter(x => x !== p) : picked.concat([p]) }
    onAboutToShow: { picked = []; listing = null; error = ""; browse("") }

    Flow {
        Layout.fillWidth: true
        spacing: 6
        Repeater {
            model: picker.places.length
            delegate: AppButton {
                required property int index
                text: picker.places[index][0]
                primary: !!picker.listing && picker.listing.path === picker.places[index][1]
                implicitHeight: 24
                onClicked: picker.browse(picker.places[index][1])
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        AppButton { text: "Up"; glyph: "up"; enabled: !!picker.listing && picker.listing.parent !== ""; onClicked: picker.browse(picker.listing.parent) }
        Field { id: pathField; objectName: "picker-path"; onAccepted: picker.browse(text) }
        Toggle { on: picker.hidden; text: "Show hidden files"; onClicked: picker.hidden = !picker.hidden }
        Words { text: "Hidden"; color: theme.dim; font.pixelSize: 12 }
    }
    Words { visible: picker.error !== ""; text: picker.error; color: theme.bad; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: 300
        radius: 8 * theme.round; color: theme.background; border.color: theme.line
        Words { visible: !!picker.listing && picker.shown.length === 0 && picker.error === ""; text: "This folder is empty."; color: theme.dim; x: 12; y: 12 }
        ListView {
            id: files
            objectName: "picker-list"
            anchors { fill: parent; margins: 4 }
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: Scroller {}
            model: picker.shown.length
            delegate: Item {
                id: entry
                required property int index
                readonly property var e: picker.shown[index]
                readonly property string path: picker.listing ? picker.join(e.name) : ""
                readonly property bool on: picker.picked.indexOf(path) >= 0
                width: files.width; height: 32
                Rectangle { anchors.fill: parent; radius: 6 * theme.round; color: entry.on ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .14) : "transparent" }
                RowLayout {
                    anchors { fill: parent; leftMargin: 8; rightMargin: 12 }
                    spacing: 10
                    Toggle { objectName: "pick-" + entry.e.name; on: entry.on; text: "Select " + entry.e.name; onClicked: picker.toggle(entry.path) }
                    Glyph { name: entry.e.type === "folder" ? "folder" : "file"; color: theme.dim; size: 16 }
                    Words {
                        text: entry.e.name + (entry.e.type === "link" ? " (link)" : "")
                        color: entry.e.type === "folder" ? theme.accent : theme.foreground
                        Layout.fillWidth: true
                        MouseArea {
                            anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                            onClicked: entry.e.type === "folder" ? picker.browse(entry.path) : picker.toggle(entry.path)
                        }
                    }
                    Words { text: entry.e.type === "file" ? Wipe.size(entry.e.size) : ""; color: theme.dim; font.pixelSize: 12 }
                }
            }
        }
    }
    Words { visible: !!picker.listing && picker.listing.truncated; text: "Only the first 5000 entries are shown."; color: theme.dim; font.pixelSize: 12 }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Words { text: picker.picked.length ? picker.picked.length + " selected" : "Tick the files and folders to add"; color: theme.dim; Layout.fillWidth: true }
        AppButton { text: "Cancel"; onClicked: picker.close() }
        AppButton { objectName: "picker-add"; text: "Add " + (picker.picked.length || ""); primary: true; enabled: picker.picked.length > 0; onClicked: { picker.close(); picker.chosen(picker.picked) } }
    }
}
