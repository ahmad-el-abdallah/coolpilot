import QtQuick
import QtQuick.Layouts
import CoolPilot
import "WipeText.js" as Wipe

// Secure wipe of files and of the free space of a drive (frontend/src/features/wipe-files/WipeFilesPage.tsx).
// Everything here is irreversible once confirmed, so the sheets say so.
ScrollPage {
    id: page
    readonly property bool shown: window.page === "wipe"
    readonly property var st: wipe.data
    readonly property bool available: !!st && st.available
    readonly property bool reviewing: !!st && st.state === "review"
    readonly property bool wiping: !!st && st.state === "wiping"
    readonly property bool done: !!st && st.state === "done"
    readonly property var items: st ? st.items : []
    readonly property var known: items.filter(i => !i.scanning && !i.blocked)
    readonly property string phase: st ? st.state + "/" + st.job : ""
    readonly property bool busy: wiping || (!!st && (st.scanning > 0 || (!!st.find && st.find.state === "running")))
    property var trash: null
    property string trashError: ""
    property var leftovers: []
    property var drives: null
    property int pick: 0
    property string typed: ""
    property string imagePath: ""
    property bool clearReadOnly: false
    readonly property var notices: ({
        "already-listed": p => p + " is already in the list.",
        "not-absolute": p => p + " isn't a full path.",
        "trash-folder": p => p + " is a trash folder. Add the items inside it (the Trash list below has Add all): wiping the folder itself would leave the records of what was in it."
    })

    // Once a second while something is happening, otherwise now and then.
    Poller { id: wipe; path: "/wipe-files"; interval: page.busy ? 1000 : 5000; active: page.shown }

    readonly property var resultsById: {
        const m = {}
        if (st) for (const r of st.results) m[r.id] = r
        return m
    }
    function total(key) { return known.reduce((s, i) => s + (i[key] || 0), 0) }
    readonly property var listed: { const m = {}; for (const i of items) m[i.path] = true; return m }
    readonly property var notListed: trash ? trash.items.filter(t => !listed[t.path]) : []
    readonly property var promises: ["wiped", "cleaned", "deleted", "blocked"].map(level => {
        const n = items.filter(i => !i.scanning && i.verdict === level).length
        if (!n) return null
        const x = Wipe.plural(n, "item")
        return { level: level, text: level === "wiped" ? x + ": overwritten and gone" : level === "cleaned" ? x + ": the drive may keep old copies"
                                    : level === "deleted" ? x + ": only deleted, so the contents may be recoverable" : x + ": blocked, and left alone" }
    }).filter(x => x !== null)
    readonly property var cautions: {
        const out = []
        if (total("otherNames")) out.push(Wipe.plural(total("otherNames"), "other name") + " elsewhere share contents with these files.")
        const programs = []
        for (const i of known) for (const p of (i.openIn || [])) if (programs.indexOf(p) < 0) programs.push(p)
        if (programs.length) out.push("Open in " + Wipe.list(programs) + ".")
        return out
    }
    // Drives where a wipe could not be sure, so wiping the free space would add something.
    readonly property var suggested: {
        if (!st || !done || st.job !== "files" || !drives) return null
        const mounts = {}
        for (const it of items) {
            const r = resultsById[it.id]
            if (it.blocked || !r || !r.removed || it.verdict === "wiped" || !it.drive || it.drive.filesystem === "nfs") continue
            mounts[it.drive.mountPoint] = true
        }
        return drives.find(d => mounts[d.mountPoint]) || null
    }
    readonly property real fraction: st && st.progress.bytesTotal ? Math.min(1, (st.progress.bytesDone || 0) / st.progress.bytesTotal) : 0

    function act(path, body, message, then) {
        client.call(page, "POST", path, body === undefined ? {} : body, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); wipe.refresh(); return }
            if (message) window.toast(message, "good")
            wipe.refresh()
            if (then) then(r)
        })
    }
    function loadTrash() {
        trashError = ""
        client.call(page, "GET", "/wipe-files/trash", null, (r, error) => {
            if (error !== "") { trash = { items: [], truncated: false }; trashError = error; return }
            trash = r
        })
    }
    function loadLeftovers() { client.call(page, "GET", "/wipe-files/leftovers", null, (r, error) => { leftovers = error === "" ? r.items : [] }) }
    function loadDrives() { client.call(page, "GET", "/wipe-files/drives", null, (r, error) => { drives = error === "" ? r.drives : [] }) }
    // The service takes at most 500 paths at a time, one batch after the other.
    function addPaths(paths) {
        if (paths.length === 0) return
        act("/wipe-files/add", { paths: paths.slice(0, 500) }, "", () => page.addPaths(paths.slice(500)))
    }
    function addTyped() { const p = typed.trim(); if (p) { typed = ""; addPaths([p]) } }
    function openSpace(index) {
        pick = index || 0
        if (index === undefined) { drives = null; loadDrives() }
        spaceSheet.open()
    }

    onAvailableChanged: if (available) { loadTrash(); loadLeftovers() }
    onPhaseChanged: {
        if (!available) return
        if (phase === "done/files") { loadDrives(); loadTrash() }
        else if (phase === "done/space") loadLeftovers()
    }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.st; text: wipe.error !== "" ? wipe.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.st && !page.st.available
            title: "Wipe files"
            subtitle: "Overwrite files so they can't be recovered, and see how sure that is before you start."
            Banner {
                tone: "info"
                Words { text: "The wipe helper isn't installed. It is a small program (coolpilot-wipe) that CoolPilot builds when CMake and Qt 6 are present. Install those and run sudo ./install.sh again."; color: theme.foreground; width: parent.width }
            }
        }

        Banner {
            visible: page.available && page.leftovers.length > 0 && !page.wiping
            tone: "warn"
            Words {
                width: parent.width - 100
                wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.foreground
                text: Wipe.plural(page.leftovers.length, "leftover folder") + " from an interrupted wipe of free space " + (page.leftovers.length === 1 ? "is" : "are") + " using "
                      + Wipe.size(page.leftovers.reduce((s, l) => s + l.bytes, 0)) + ". It can fill a drive until it is removed."
            }
            AppButton { objectName: "leftovers-remove"; text: "Remove"; onClicked: page.act("/wipe-files/leftovers/remove", {}, "", r => page.leftovers = r.items) }
        }

        Card {
            visible: page.available
            title: "Secure wipe"
            subtitle: "Overwrites files where they are stored, then deletes them, and tells you beforehand how sure it can be that they're gone."
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Badge { visible: page.wiping; text: page.st && page.st.job === "space" ? "wiping free space…" : "wiping…"; tone: "warn" }
                AppButton { objectName: "add-files"; visible: !page.wiping; text: "Add files or folders…"; onClicked: picker.open() }
                AppButton { objectName: "wipe-space"; visible: !page.wiping; text: "Wipe free space…"; onClicked: page.openSpace() }
            }
            Banner { visible: !!page.st && !!page.st.error; tone: "bad"; Words { text: page.st && page.st.error ? page.st.error : ""; color: theme.foreground; width: parent.width; wrapMode: Text.Wrap; elide: Text.ElideNone } }
            Banner { visible: page.known.some(i => i.drive && i.drive.encrypted); tone: "info"; Words { text: Wipe.ENCRYPTED_NOTE; color: theme.foreground; width: parent.width; wrapMode: Text.Wrap; elide: Text.ElideNone } }
            Banner {
                visible: !!page.st && !!page.st.notice
                tone: "info"
                Words {
                    width: parent.width; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.foreground
                    text: !page.st || !page.st.notice ? "" : (page.notices[page.st.notice.kind] ? page.notices[page.st.notice.kind](page.st.notice.path) : page.st.notice.path)
                }
            }

            // a free-space job
            ColumnLayout {
                visible: !!page.st && page.st.job === "space" && (page.wiping || page.done)
                Layout.fillWidth: true
                spacing: 6
                Heading { visible: page.done && !!page.st && !!page.st.space; text: page.st && page.st.space ? Wipe.spaceHeading(page.st.space) : ""; font.pixelSize: 15; Layout.fillWidth: true }
                Words { visible: page.wiping; text: "Filling the free space with random data, then deleting it. The temporary files are removed when this ends or is stopped."; color: theme.body; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
                Repeater {
                    model: page.done && page.st && page.st.space ? Wipe.spaceLines(page.st.space).length : 0
                    delegate: Words {
                        required property int index
                        readonly property var lines: Wipe.spaceLines(page.st.space)
                        text: lines[index]; color: index === lines.length - 1 ? theme.dim : theme.body
                        wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true
                    }
                }
            }

            // the empty list
            ColumnLayout {
                visible: !!page.st && page.st.job === "files" && page.items.length === 0
                Layout.fillWidth: true
                spacing: 8
                Heading { text: "Nothing to wipe yet"; Layout.alignment: Qt.AlignHCenter }
                Words { text: "Choose files or folders, or paste a path. Nothing is changed until you confirm."; color: theme.dim; Layout.alignment: Qt.AlignHCenter }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Field { objectName: "wipe-path"; placeholderText: "/home/you/Downloads/passport-scan.pdf"; text: page.typed; onTextEdited: page.typed = text; onAccepted: page.addTyped() }
                    AppButton { text: "Add"; enabled: page.typed.trim() !== ""; onClicked: page.addTyped() }
                    AppButton { text: "Browse…"; primary: true; onClicked: picker.open() }
                }
            }

            // the list
            ColumnLayout {
                visible: !!page.st && page.st.job === "files" && page.items.length > 0
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: page.st && page.st.job === "files" ? page.items.length : 0
                    delegate: WipeItemRow {
                        required property int index
                        it: page.items[index]
                        result: page.resultsById[it.id]
                        done: page.done
                        editable: page.reviewing
                        onRemoveRequested: page.act("/wipe-files/remove", { id: it.id })
                    }
                }
            }

            // progress
            ColumnLayout {
                visible: page.wiping
                Layout.fillWidth: true
                spacing: 6
                Rectangle {
                    Layout.fillWidth: true; height: 8; radius: 4 * theme.round; color: theme.button
                    Accessible.role: Accessible.ProgressBar
                    Rectangle { width: parent.width * page.fraction; height: parent.height; radius: parent.radius; color: theme.accent }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Words {
                        Layout.fillWidth: true; color: theme.foreground
                        text: !page.st ? "" : page.st.stopping ? "Stopping at the next safe place…"
                              : Wipe.size(page.st.progress.bytesDone) + " of " + Wipe.size(page.st.progress.bytesTotal) + (page.st.job === "space" ? " written" : " overwritten")
                                + (page.st.job === "files" && page.st.progress.filesTotal ? " · " + (page.st.progress.filesDone || 0) + " of " + Wipe.plural(page.st.progress.filesTotal, "file") : "")
                    }
                    Words { color: theme.dim; text: !page.st ? "" : (page.st.progress.speed ? Wipe.size(page.st.progress.speed) + "/s · " : "") + Wipe.seconds(page.st.progress.elapsed || 0) }
                }
                Words { visible: !!page.st && page.st.job === "files" && !!page.st.progress.path; text: page.st && page.st.progress.path ? page.st.progress.path : ""; color: theme.dim; font.pixelSize: 12; elide: Text.ElideMiddle; Layout.fillWidth: true }
                AppButton { objectName: "wipe-stop"; text: "Stop"; danger: true; enabled: !!page.st && !page.st.stopping; Layout.alignment: Qt.AlignRight; onClicked: stopSheet.open() }
            }

            // the footer
            RowLayout {
                visible: !!page.st && page.st.job === "files" && page.items.length > 0 && !page.wiping
                Layout.fillWidth: true
                spacing: 8
                Words {
                    Layout.fillWidth: true; color: theme.foreground
                    text: {
                        if (!page.st) return ""
                        if (page.done) {
                            const removed = page.items.reduce((s, i) => s + ((page.resultsById[i.id] || {}).removed || 0), 0)
                            const left = page.items.reduce((s, i) => { const r = page.resultsById[i.id]; return s + (r && !i.blocked ? r.expected - r.removed : 0) }, 0)
                            return Wipe.plural(removed, "file") + " removed." + (left > 0 ? " " + Wipe.plural(left, "file") + " left." : "")
                        }
                        return Wipe.plural(page.total("files"), "file") + " · " + Wipe.size(page.total("bytes")) + (page.st.scanning > 0 ? " · checking…" : "")
                    }
                }
                AppButton { objectName: "wipe-clear"; text: page.done ? "New list" : "Clear"; onClicked: page.act("/wipe-files/clear") }
                AppButton { objectName: "wipe-go"; visible: page.reviewing; text: "Wipe…"; danger: true; enabled: !!page.st && page.st.ready; onClicked: { page.clearReadOnly = false; wipeSheet.open() } }
            }
            RowLayout {
                visible: page.done && !!page.st && page.st.job === "space"
                Layout.fillWidth: true
                Words { Layout.fillWidth: true; color: theme.foreground; text: page.st && page.st.space ? Wipe.size(page.st.space.written) + " written" : "" }
                AppButton { text: "New list"; onClicked: page.act("/wipe-files/clear") }
            }

            RowLayout {
                visible: !!page.suggested
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Words { text: page.suggested ? "Some of this may still be on " + Wipe.driveName(page.suggested.mountPoint) + "." : ""; color: theme.foreground; font.weight: Font.DemiBold; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
                    Words { text: "Wiping the free space overwrites what deleted files left behind on that drive."; color: theme.dim; font.pixelSize: 12; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
                }
                AppButton { text: "Wipe free space…"; primary: true; onClicked: page.openSpace(page.drives.indexOf(page.suggested)) }
            }
        }

        // what is still in the trash
        Card {
            visible: page.available
            title: "Trash"
            subtitle: "Things you deleted that are still on the drive. Add them to the list to wipe them for good, together with the record of where they came from."
            Flow {
                visible: !page.wiping
                Layout.fillWidth: true
                spacing: 8
                AppButton { text: "Refresh"; onClicked: page.loadTrash() }
                AppButton { objectName: "trash-add-all"; text: "Add all"; enabled: page.notListed.length > 0; onClicked: page.addPaths(page.notListed.map(t => t.path)) }
            }
            Words { visible: page.trashError !== ""; text: page.trashError; color: theme.bad; Layout.fillWidth: true }
            Words { visible: !page.trash; text: "Looking in the trash…"; color: theme.dim }
            Words { visible: !!page.trash && page.trash.items.length === 0 && page.trashError === ""; text: "Your trash is empty, on this computer's drives."; color: theme.dim }
            Repeater {
                model: page.trash ? Math.min(200, page.trash.items.length) : 0
                delegate: RowLayout {
                    id: trashRow
                    required property int index
                    readonly property var t: page.trash.items[index]
                    Layout.fillWidth: true
                    spacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Words { text: trashRow.t.name; color: theme.foreground; font.weight: Font.DemiBold; Layout.fillWidth: true }
                        Words {
                            Layout.fillWidth: true; color: theme.dim; font.pixelSize: 12; elide: Text.ElideMiddle
                            text: [trashRow.t.origin ? "from " + trashRow.t.origin : "no record of where it came from", trashRow.t.deleted ? trashRow.t.deleted.replace("T", " ") : "",
                                   trashRow.t.type === "folder" ? "folder" : Wipe.size(trashRow.t.bytes), trashRow.t.where === "home" ? "your trash" : trashRow.t.where].filter(x => x !== "").join(" · ")
                        }
                    }
                    Words { visible: !!page.listed[trashRow.t.path]; text: "In the list"; color: theme.dim }
                    AppButton { objectName: "trash-add-" + trashRow.index; visible: !page.listed[trashRow.t.path]; text: "Add"; enabled: !page.wiping; implicitHeight: 24; onClicked: page.addPaths([trashRow.t.path]) }
                }
            }
            Words { visible: !!page.trash && page.trash.items.length > 200; text: page.trash ? "and " + (page.trash.items.length - 200) + " more. Add all includes them." : ""; color: theme.dim }
            Words { visible: !!page.trash && page.trash.truncated; text: page.trash ? "There are more than " + page.trash.items.length + " items. Wipe these, then refresh to see the rest." : ""; color: theme.dim }
        }

        // look in a disk image for deleted files
        Card {
            visible: page.available
            title: "Find deleted files"
            subtitle: "A read-only look at a disk image for deleted files that may still be there. Nothing is changed, and nothing is wiped by looking."
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Field {
                    objectName: "find-path"
                    placeholderText: "/path/to/disk.img (one filesystem, not a whole disk)"
                    text: page.imagePath
                    onTextEdited: page.imagePath = text
                    onAccepted: if (page.imagePath.trim() !== "") page.act("/wipe-files/find", { path: page.imagePath.trim() })
                }
                AppButton { text: "Look"; enabled: page.imagePath.trim() !== "" && !(page.st && page.st.find && page.st.find.state === "running"); onClicked: page.act("/wipe-files/find", { path: page.imagePath.trim() }) }
            }
            readonly property var find: page.st ? page.st.find : null
            Words { visible: !!parent.find && parent.find.state === "running"; text: parent.find ? "Looking in " + parent.find.path + "…" : ""; color: theme.dim }
            Words { visible: !!parent.find && parent.find.state === "done" && !!parent.find.error; text: parent.find && parent.find.error ? parent.find.error : ""; color: theme.bad; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
            ColumnLayout {
                id: found
                visible: !!parent.find && parent.find.state === "done" && !parent.find.error
                Layout.fillWidth: true
                spacing: 6
                readonly property var f: parent.find
                Words {
                    visible: !!found.f && (found.f.total || 0) === 0
                    text: "Nothing found by this scan. That does not mean nothing can be recovered: ext4 clears a deleted file's record, and a scan never sees what a different tool left."
                    color: theme.dim; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true
                }
                Words { visible: !!found.f && (found.f.total || 0) > 0; text: found.f ? Wipe.plural(found.f.total || 0, "deleted file") + ": " + Wipe.foundSummary(found.f) : ""; color: theme.foreground; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
                Repeater {
                    model: found.f && found.f.files ? Math.min(200, found.f.files.length) : 0
                    delegate: RowLayout {
                        id: foundRow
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
        }

        Card {
            visible: page.available
            title: "What the badges mean"
            subtitle: "Shown before the wipe as a promise, and after it as what was kept."
            Repeater {
                model: Wipe.LEGEND.length
                delegate: RowLayout {
                    required property int index
                    Layout.fillWidth: true
                    spacing: 12
                    Badge { text: Wipe.OUTCOME_LABEL[Wipe.LEGEND[index].id]; tone: Wipe.OUTCOME_TONE[Wipe.LEGEND[index].id]; Layout.alignment: Qt.AlignTop; Layout.preferredWidth: 80 }
                    Words { text: Wipe.LEGEND[index].text; color: theme.dim; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
                }
            }
            Words {
                text: "Encrypted drives (LUKS, VeraCrypt) protect deleted data best: without the key it is unreadable, so \"Cleaned\" matters less there. Wiping never reaches backups, cloud copies, snapshots, thumbnails, app caches or remapped sectors. Before you sell or give away an SSD, use the drive's own secure erase. The helper runs as "
                      + (page.st && page.st.user ? page.st.user : "your desktop user") + ", never as root."
                color: theme.dim; font.pixelSize: 12; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true
            }
        }
    }

    WipePicker { id: picker; onChosen: paths => page.addPaths(paths) }

    Confirm {
        id: wipeSheet
        title: "Wipe " + Wipe.plural(page.total("files"), "file") + " (" + Wipe.size(page.total("bytes")) + ")?"
        okText: "Wipe"; danger: true
        body: "This can't be undone."
        onAccepted: page.act("/wipe-files/wipe", { clear_read_only: page.clearReadOnly })
        Repeater {
            model: page.promises.length
            delegate: RowLayout {
                required property int index
                readonly property var pr: page.promises[index]
                Layout.fillWidth: true
                spacing: 10
                Badge { text: Wipe.OUTCOME_LABEL[pr.level]; tone: Wipe.OUTCOME_TONE[pr.level]; Layout.preferredWidth: 80 }
                Words { text: pr.text; color: theme.body; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
            }
        }
        Repeater {
            model: page.cautions.length
            delegate: Words { required property int index; text: page.cautions[index]; color: theme.warning; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
        }
        RowLayout {
            visible: page.total("readOnly") > 0
            Layout.fillWidth: true
            spacing: 10
            Toggle { objectName: "clear-read-only"; on: page.clearReadOnly; text: "Also delete read-only items"; onClicked: page.clearReadOnly = !page.clearReadOnly }
            Words { text: "Also delete " + Wipe.plural(page.total("readOnly"), "read-only item"); color: theme.body }
        }
    }

    Confirm {
        id: stopSheet
        title: page.st && page.st.job === "space" ? "Stop wiping free space?" : "Stop the wipe?"
        okText: "Stop"; danger: true
        body: page.st && page.st.job === "space"
              ? "It stops at the next safe place and deletes the temporary files. The free space it has not reached stays as it was."
              : "It stops at the next safe place. Files already wiped stay gone; the rest are left as they are."
        onAccepted: page.act("/wipe-files/stop")
    }

    Sheet {
        id: spaceSheet
        title: "Wipe free space"
        sheetWidth: 640
        readonly property var drive: page.drives && page.drives.length > page.pick ? page.drives[page.pick] : null
        Words { text: "Fills the empty space of a drive with random data, and then deletes it again. This overwrites what earlier deleted files left behind."; color: theme.dim; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
        Words { visible: !page.drives; text: "Looking at the drives…"; color: theme.dim }
        Words { visible: !!page.drives && page.drives.length === 0; text: "No drive here can be wiped. A drive needs a filesystem you can write in."; color: theme.foreground; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
        Repeater {
            model: page.drives ? page.drives.length : 0
            delegate: Rectangle {
                id: driveRow
                required property int index
                readonly property var d: page.drives[index]
                objectName: "drive-" + index
                Layout.fillWidth: true
                implicitHeight: info.implicitHeight + 16
                radius: 8 * theme.round
                color: page.pick === index ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .14) : theme.button
                border.color: page.pick === index ? theme.accent : "transparent"
                Accessible.role: Accessible.RadioButton
                Accessible.name: Wipe.driveName(d.mountPoint)
                ColumnLayout {
                    id: info
                    anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 12 }
                    spacing: 0
                    Words { text: Wipe.driveName(driveRow.d.mountPoint); color: theme.foreground; font.weight: Font.DemiBold; Layout.fillWidth: true }
                    Words {
                        Layout.fillWidth: true; color: theme.dim; font.pixelSize: 12
                        text: [driveRow.d.filesystem, Wipe.driveKind(driveRow.d), Wipe.size(driveRow.d.free) + " free of " + Wipe.size(driveRow.d.total), driveRow.d.encrypted ? "encrypted" : ""].filter(x => x !== "").join(" · ")
                    }
                }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: page.pick = driveRow.index }
            }
        }
        Repeater {
            model: spaceSheet.drive ? Wipe.driveWarnings(spaceSheet.drive).length : 0
            delegate: Words {
                required property int index
                text: Wipe.driveWarnings(spaceSheet.drive)[index]
                color: index === 0 ? theme.foreground : theme.dim
                font.pixelSize: index === 0 ? 14 : 12
                wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true
            }
        }
        Words {
            visible: !!spaceSheet.drive
            text: spaceSheet.drive ? "Takes a long time: roughly " + Wipe.duration(Math.max(0, spaceSheet.drive.free - spaceSheet.drive.reserve), spaceSheet.drive.media) + " at typical speeds. The real time shows once it starts." : ""
            color: theme.dim; font.pixelSize: 12; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            AppButton { text: "Cancel"; onClicked: spaceSheet.close() }
            AppButton {
                objectName: "space-start"
                text: "Start"; primary: true; enabled: !!spaceSheet.drive
                onClicked: { spaceSheet.close(); page.act("/wipe-files/space", { folder: spaceSheet.drive.folder }) }
            }
        }
    }
}
