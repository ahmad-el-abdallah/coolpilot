import QtQuick
import QtQuick.Layouts
import CoolPilot
import "WipeText.js" as Wipe
import "RecoverText.js" as Recover

// The recover side of the page: open a drive, look for deleted files, and copy them to another drive.
// The helper only reads the drive, so nothing here needs a warning before it; the one danger is using the drive, and that is said first.
Item {
    id: page
    implicitHeight: content.implicitHeight
    readonly property bool shown: window.page === "wipe"
    readonly property var st: rec.data
    readonly property bool available: !!st && st.available
    readonly property string phase: st ? st.state : ""
    readonly property bool open: available && phase !== "idle" && phase !== "opening"
    readonly property bool busy: phase !== "" && phase !== "idle" && phase !== "open"
    readonly property var tools: st && st.tools ? st.tools : ({ photorec: true, ddrescue: true })
    readonly property int total: st ? st.counts.total : 0
    readonly property bool hasResults: open && (total > 0 || st.scanned !== "")
    property string imagePath: ""

    // The list: what is asked for, and the page of it that came back
    property string text: ""
    property string kind: ""
    property string fileState: "usable"
    property string sort: ""
    property int from: 0
    readonly property int pageSize: 50
    property var found: null
    property var chosen: ({})   // number: size
    readonly property var chosenIds: Object.keys(chosen).map(Number)
    readonly property string wanted: open ? [text, kind, fileState, sort, from, total].join("\n") : ""

    // Once a second while something is happening, or until the helper (which the list of drives starts) has said what it can do.
    Poller { id: rec; path: "/recover"; interval: page.busy || (page.available && !page.st.tools) ? 1000 : 5000; active: page.shown }
    // A drive that is plugged in shows up by itself.
    Poller { id: drives; path: "/recover/drives"; interval: 5000; active: page.shown && page.available && page.phase === "idle" }

    function act(path, body, then) {
        client.call(page, "POST", "/recover/" + path, body || {}, (r, error) => {
            if (error !== "") window.toast(error, "bad")
            rec.refresh()
            if (error === "" && then) then(r)
        })
    }
    function filterNow() { return { text: text, kind: kind, state: fileState } }
    function load() {
        if (!open) { found = null; return }
        const q = "text=" + encodeURIComponent(text) + "&kind=" + kind + "&state=" + fileState + "&sort=" + sort + "&from=" + from + "&count=" + pageSize
        const asked = wanted
        client.call(page, "GET", "/recover/results?" + q, null, (r, error) => { if (error === "" && asked === wanted) found = r })
    }
    function toggle(file) {
        const c = Object.assign({}, chosen)
        if (c[file.id] === undefined) c[file.id] = file.size
        else delete c[file.id]
        chosen = c
    }
    function scan(deep) {
        // A deep scan after a quick one adds to its list; any other starts a new one, with new numbers.
        if (!deep || st.scanned !== "quick") { chosen = {}; from = 0; found = null }
        act("scan", { deep: deep })
    }
    onWantedChanged: Qt.callLater(load)
    onOpenChanged: { chosen = {}; from = 0; text = ""; kind = ""; fileState = "usable" }

    ColumnLayout {
        id: content
        width: parent.width
        spacing: 14
        Words { visible: !page.st; text: rec.error !== "" ? rec.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.st && !page.st.available
            title: "Recover deleted files"
            subtitle: "Bring back files that were deleted from a hard disk or a USB stick."
            Banner {
                tone: "info"
                Paragraph { width: parent.width; color: theme.foreground; text: "The recovery helper isn't installed. It is a small program (coolpilot-recover) that CoolPilot builds when CMake, Qt 6, The Sleuth Kit and libfuse 3 are present. Install those and run sudo ./install.sh again." }
            }
        }

        Banner {
            visible: page.available && !page.open
            tone: "warn"
            Paragraph { width: parent.width; color: theme.foreground; text: "Stop using the drive the files were on. Anything written to it can destroy what you want back. CoolPilot only reads it, and puts what it finds on another drive." }
        }
        Banner { visible: page.available && page.st.error !== ""; tone: "bad"; Paragraph { objectName: "recover-error"; width: parent.width; color: theme.foreground; text: page.st ? page.st.error : "" } }

        // choose a drive
        Card {
            visible: page.available && !page.open
            title: "Which drive were they on?"
            subtitle: "Plug it in and it appears here. Opening it asks for your password."
            Words { visible: page.phase === "opening"; text: page.st ? Recover.working(page.st) : ""; color: theme.accent }
            Words { visible: !drives.data; text: drives.error !== "" ? drives.error : "Looking at the drives…"; color: drives.error !== "" ? theme.bad : theme.dim; Layout.fillWidth: true }
            Words { visible: !!drives.data && !drives.data.drives.some(d => !d.system); text: "No other drive is connected."; color: theme.foreground }
            Repeater {
                model: drives.data ? drives.data.drives.length : 0
                delegate: RowLayout {
                    id: driveRow
                    required property int index
                    readonly property var d: drives.data.drives[index]
                    Layout.fillWidth: true
                    spacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        RowLayout {
                            spacing: 8
                            Words { text: driveRow.d.name || driveRow.d.id; color: theme.foreground; font.weight: Font.DemiBold }
                            Badge { text: Recover.CHANCE_LABEL[driveRow.d.chance]; tone: Recover.CHANCE_TONE[driveRow.d.chance] }
                        }
                        Paragraph { text: Recover.driveDetails(driveRow.d); color: theme.body; font.pixelSize: 12; Layout.fillWidth: true }
                        Paragraph { text: Recover.chanceWhy(driveRow.d); color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
                    }
                    AppButton { objectName: "open-" + driveRow.index; visible: !driveRow.d.system; text: "Open"; primary: true; enabled: page.phase === "idle"; onClicked: page.act("open", { drive: driveRow.d.id }) }
                }
            }
            Words { text: "Or a copy of a whole drive, made earlier:"; color: theme.dim; font.pixelSize: 12 }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Field { objectName: "recover-image"; placeholderText: "/path/to/drive.img"; text: page.imagePath; onTextEdited: page.imagePath = text; onAccepted: if (openImage.enabled) openImage.clicked() }
                AppButton { id: openImage; text: "Open image"; enabled: page.phase === "idle" && page.imagePath.trim() !== ""; onClicked: page.act("open", { image: page.imagePath.trim() }) }
            }
        }

        // the open drive
        Card {
            visible: page.open
            title: page.open ? page.st.drive.name || "Drive" : ""
            subtitle: page.open ? Wipe.size(page.st.drive.size) + (page.st.copy !== "" ? " · working from the copy " + page.st.copy + ", so the drive can be unplugged" : " · open for reading only") : ""
            Flow {
                visible: !page.busy
                Layout.fillWidth: true
                spacing: 8
                AppButton { objectName: "scan-quick"; text: page.st && page.st.scanned !== "" ? "Quick scan again" : "Quick scan"; primary: !page.st || page.st.scanned === ""; onClicked: page.scan(false) }
                AppButton { objectName: "scan-deep"; text: "Deep scan"; primary: !!page.st && page.st.scanned === "quick"; enabled: page.tools.photorec; onClicked: page.scan(true) }
                AppButton { objectName: "copy-drive"; visible: !!page.st && page.st.copy === "" && page.st.drive.media !== "image"; text: "Copy the drive first…"; enabled: page.tools.ddrescue; onClicked: placeSheet.ask("copy") }
                AppButton { objectName: "close-drive"; text: "Close"; onClicked: page.act("close") }
            }
            Paragraph {
                visible: !page.busy && !!page.st && page.st.scanned === ""
                text: "The quick scan reads what the drive remembers about deleted files, with their names and folders. It often takes under a minute. The deep scan also reads the whole drive and finds files by their contents, so it works after formatting and on Linux drives too, but the names are lost and a large hard disk takes hours."
                color: theme.dim; Layout.fillWidth: true
            }
            Paragraph {
                visible: !page.busy && page.open && page.st.scanned === "" && page.st.copy === "" && page.st.drive.media !== "image"
                text: "If the drive clicks, is very slow or disappears, copy it first: every read wears a dying drive, and a copy is read once. It needs as much free space as the drive is large."
                color: theme.dim; Layout.fillWidth: true
            }
            Paragraph {
                visible: page.open && (!page.tools.photorec || !page.tools.ddrescue)
                text: [page.tools.photorec ? "" : "The deep scan needs PhotoRec: install the testdisk package.", page.tools.ddrescue ? "" : "Copying a drive needs GNU ddrescue: install the ddrescue package (gddrescue on Debian and Ubuntu)."].filter(x => x !== "").join(" ")
                color: theme.warning; Layout.fillWidth: true
            }

            ColumnLayout {
                visible: page.open && page.busy
                Layout.fillWidth: true
                spacing: 6
                Rectangle {
                    visible: !!page.st && !!page.st.progress && page.st.progress.fraction >= 0
                    Layout.fillWidth: true; height: 8; radius: 4 * theme.round; color: theme.button
                    Accessible.role: Accessible.ProgressBar
                    Rectangle { width: parent.width * Math.max(0, Math.min(1, page.st && page.st.progress ? page.st.progress.fraction : 0)); height: parent.height; radius: parent.radius; color: theme.accent }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Paragraph { objectName: "recover-working"; Layout.fillWidth: true; color: theme.foreground; text: !page.st ? "" : page.st.stopping ? "Stopping…" : Recover.working(page.st) }
                    Words { color: theme.dim; text: page.st ? Recover.timing(page.st.progress) : "" }
                    AppButton { objectName: "recover-stop"; text: "Stop"; enabled: !!page.st && !page.st.stopping; onClicked: page.act("stop") }
                }
                Paragraph { visible: page.phase === "copying"; text: "A copy that is stopped goes on where it was the next time."; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
            }
            Repeater {
                model: page.st ? page.st.notes.length : 0
                delegate: Paragraph { required property int index; text: page.st.notes[index]; color: theme.body; Layout.fillWidth: true }
            }
            Paragraph { visible: !!page.st && page.st.badReads > 0; text: page.st ? Wipe.plural(page.st.badReads, "place") + " on the drive could not be read. If the number grows, stop and copy the drive first." : ""; color: theme.warning; Layout.fillWidth: true }
        }

        // what was restored
        Card {
            visible: page.open && !!page.st && !!page.st.restored.folder
            title: "Restored"
            Repeater {
                model: page.st && page.st.restored.folder ? Recover.restoredLines(page.st.restored).length : 0
                delegate: Paragraph { required property int index; text: Recover.restoredLines(page.st.restored)[index]; color: theme.foreground; Layout.fillWidth: true }
            }
            Repeater {
                model: page.st && page.st.restored.problems ? Math.min(5, page.st.restored.problems.length) : 0
                delegate: Paragraph { required property int index; readonly property var p: page.st.restored.problems[index]; text: p.name + ": " + p.why; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Words { text: page.st && page.st.restored.folder ? page.st.restored.folder : ""; color: theme.dim; elide: Text.ElideMiddle; Layout.fillWidth: true }
                AppButton { text: "Open folder"; glyph: "folder"; onClicked: client.openInBrowser("file://" + encodeURI(page.st.restored.folder)) }
            }
        }

        // what was found
        Card {
            visible: page.hasResults
            title: "Deleted files"
            subtitle: page.total > 0 ? Recover.foundSummary(page.st.counts) : ""
            Paragraph {
                visible: page.total === 0 && !page.busy
                text: page.st && page.st.scanned === "deep" ? "Nothing was found. The space of the deleted files has been used again, or was erased."
                      : "The drive remembers no deleted files. That is normal for Linux drives and after formatting: a deep scan can still find them by their contents."
                color: theme.foreground; Layout.fillWidth: true
            }
            Flow {
                visible: page.total > 0
                Layout.fillWidth: true
                spacing: 8
                Field { objectName: "recover-filter"; width: 240; placeholderText: "Name or folder…"; text: page.text; onTextEdited: { page.text = text; page.from = 0 } }
                Select { objectName: "recover-kind"; width: 150; options: Recover.KINDS; labels: Recover.KIND_LABEL; current: page.kind; onPicked: v => { page.kind = v; page.from = 0 } }
                Select { objectName: "recover-state"; width: 230; options: Recover.STATES; labels: Recover.STATE_FILTER; current: page.fileState; onPicked: v => { page.fileState = v; page.from = 0 } }
                Select { objectName: "recover-sort"; width: 150; options: Recover.SORTS; labels: Recover.SORT_LABEL; current: page.sort; onPicked: v => { page.sort = v; page.from = 0 } }
            }
            Words { visible: page.total > 0 && !!page.found && page.found.total === 0; text: "No file matches."; color: theme.dim }
            Repeater {
                model: page.found ? page.found.items.length : 0
                delegate: RowLayout {
                    id: fileRow
                    required property int index
                    readonly property var f: page.found.items[index] || ({ id: 0, name: "", folder: "", size: 0, time: 0, state: "lost", named: true })
                    objectName: "found-file-" + index
                    Layout.fillWidth: true
                    spacing: 12
                    Toggle { objectName: "choose-" + fileRow.index; on: page.chosen[fileRow.f.id] !== undefined; enabled: fileRow.f.state !== "lost"; text: "Select " + fileRow.f.name; onClicked: page.toggle(fileRow.f) }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Words { text: fileRow.f.name; color: theme.foreground; font.weight: Font.DemiBold; elide: Text.ElideMiddle; Layout.fillWidth: true }
                        Words { text: Recover.fileDetails(fileRow.f); color: theme.dim; font.pixelSize: 12; elide: Text.ElideMiddle; Layout.fillWidth: true }
                    }
                    Badge { text: Recover.STATE_LABEL[fileRow.f.state]; tone: Recover.STATE_TONE[fileRow.f.state] }
                }
            }
            RowLayout {
                visible: !!page.found && page.found.total > page.pageSize
                Layout.fillWidth: true
                spacing: 8
                AppButton { objectName: "found-back"; text: "Back"; enabled: page.from > 0; onClicked: page.from = Math.max(0, page.from - page.pageSize) }
                AppButton { objectName: "found-next"; text: "Next"; enabled: !!page.found && page.from + page.pageSize < page.found.total; onClicked: page.from += page.pageSize }
                Words { text: page.found ? (page.from + 1) + "–" + Math.min(page.from + page.pageSize, page.found.total) + " of " + page.found.total : ""; color: theme.dim; Layout.fillWidth: true }
            }
            Flow {
                visible: page.total > 0
                Layout.fillWidth: true
                spacing: 8
                AppButton {
                    objectName: "restore-chosen"
                    text: page.chosenIds.length ? "Restore " + Wipe.plural(page.chosenIds.length, "file") + "…" : "Restore selected…"
                    primary: page.chosenIds.length > 0; enabled: !page.busy && page.chosenIds.length > 0; onClicked: placeSheet.ask("chosen")
                }
                AppButton {
                    objectName: "restore-all"
                    text: page.found ? "Restore all " + page.found.total + " in this list (" + Wipe.size(page.found.bytes) + ")…" : "Restore all…"
                    enabled: !page.busy && !!page.found && page.found.total > 0 && page.fileState !== "lost"; onClicked: placeSheet.ask("all")
                }
                AppButton { visible: page.chosenIds.length > 0; flat: true; text: "Clear selection"; onClicked: page.chosen = {} }
            }
        }

        Card {
            visible: page.hasResults && page.total > 0
            title: "What the badges mean"
            subtitle: "What is known before restoring. None of it is a promise."
            Repeater {
                model: Recover.LEGEND.length
                delegate: RowLayout {
                    required property int index
                    Layout.fillWidth: true
                    spacing: 12
                    Badge { text: Recover.STATE_LABEL[Recover.LEGEND[index].id]; tone: Recover.STATE_TONE[Recover.LEGEND[index].id]; Layout.alignment: Qt.AlignTop; Layout.preferredWidth: 100 }
                    Paragraph { text: Recover.LEGEND[index].text; color: theme.dim; Layout.fillWidth: true }
                }
            }
        }
    }

    // Where to put the files, or the copy of the drive
    Sheet {
        id: placeSheet
        property string purpose: "all"   // "chosen", "all" or "copy"
        property var places: null
        property string folder: ""
        readonly property real needed: purpose === "copy" ? (page.st && page.st.drive.size ? page.st.drive.size : 0)
                                       : purpose === "all" ? (page.found ? page.found.bytes : 0) : page.chosenIds.reduce((s, id) => s + page.chosen[id], 0)
        function ask(what) {
            purpose = what
            places = null
            folder = ""
            open()
            client.call(page, "GET", "/recover/places", null, (r, error) => {
                places = error === "" ? r.places : []
                const roomy = places.find(p => p.free > needed)
                folder = roomy ? roomy.folder : ""
            })
        }
        function start() {
            close()
            const body = { folder: folder.trim() }
            if (purpose === "copy") return page.act("copy", body)
            if (purpose === "chosen") body.ids = page.chosenIds
            page.act("restore", purpose === "all" ? Object.assign(body, page.filterNow()) : body)
        }
        title: purpose === "copy" ? "Where should the copy go?" : "Where should the files go?"
        sheetWidth: 640
        Paragraph {
            text: placeSheet.purpose === "copy" ? "The copy needs up to " + Wipe.size(placeSheet.needed) + ". Afterwards everything is read from the copy, and the drive can rest."
                                                : "They need " + Wipe.size(placeSheet.needed) + ", and go into a new folder there. The drive they come from isn't offered."
            color: theme.dim; Layout.fillWidth: true
        }
        Words { visible: !placeSheet.places; text: "Looking for places…"; color: theme.dim }
        Repeater {
            model: placeSheet.places ? placeSheet.places.length : 0
            delegate: Rectangle {
                id: placeRow
                required property int index
                readonly property var p: placeSheet.places[index]
                readonly property bool picked: placeSheet.folder === p.folder
                objectName: "place-" + index
                Layout.fillWidth: true
                implicitHeight: placeInfo.implicitHeight + 16
                radius: 8 * theme.round
                color: picked ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, .14) : theme.button
                border.color: picked ? theme.accent : "transparent"
                activeFocusOnTab: true
                Keys.onSpacePressed: placeSheet.folder = p.folder
                Keys.onReturnPressed: placeSheet.folder = p.folder
                Accessible.role: Accessible.RadioButton
                Accessible.name: p.name
                Accessible.checked: picked
                FocusRing { corner: 10; shown: placeRow.activeFocus }
                ColumnLayout {
                    id: placeInfo
                    anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 12 }
                    spacing: 0
                    Words { text: placeRow.p.name; color: theme.foreground; font.weight: Font.DemiBold; Layout.fillWidth: true }
                    Words { text: placeRow.p.folder + " · " + Wipe.size(placeRow.p.free) + " free" + (placeRow.p.free < placeSheet.needed ? ", which is too little" : ""); color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
                }
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: placeSheet.folder = placeRow.p.folder }
            }
        }
        Field { objectName: "place-folder"; placeholderText: "Another folder, with its full path"; text: placeSheet.folder; onTextEdited: placeSheet.folder = text; onAccepted: if (placeSheet.folder.trim() !== "") placeSheet.start() }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            AppButton { text: "Cancel"; onClicked: placeSheet.close() }
            AppButton { objectName: "place-start"; text: placeSheet.purpose === "copy" ? "Copy" : "Restore"; primary: true; enabled: placeSheet.folder.trim() !== ""; onClicked: placeSheet.start() }
        }
    }
}
