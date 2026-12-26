import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Format.js" as Fmt

// Saved settings sets, and the backup file (frontend/src/features/profiles/ProfilesPage.tsx and BackupCard.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "profiles"
    readonly property var info: profiles.data
    property string deleting: ""          // the profile that is asked about
    // the backup file being restored
    property var backupData: null
    property var backupInfo: null
    property var parts: ["profiles", "stability", "preferences"]
    property string fileError: ""
    property bool busy: false
    readonly property var partList: [{ id: "profiles", label: "Saved profiles" }, { id: "stability", label: "Stability mode setup" },
                                     { id: "preferences", label: "Preferences", hint: "Stability on/off, boot profile, fan mode, charge limit, keyboard lighting, night light, alerts, black box, warranty and repair-report notes" }]

    Poller { id: profiles; path: "/profiles"; interval: 10000; active: page.shown }

    // runs a request, says what it did and refreshes what it changed
    function run(method, path, body, message) {
        client.call(page, method, path, body, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); profiles.refresh(); return }
            if (r.profiles) profiles.put(r); else profiles.refresh()
            const s = r.results ? Fmt.summarize(r.results) : { failed: [], notes: [] }
            if (s.failed.length) window.toast("Partly applied — " + s.failed.join("; "), "bad")
            else window.toast(s.notes.length ? message + " (" + s.notes.join("; ") + ")" : message, "good")
            store.refresh()
        })
    }
    function valueLabel(k, v) {
        const s = store.byKey[k]
        const name = s ? s.label : k
        if (v === "__default__") return name + ": default"
        if (v === "__max__") return name + ": highest allowed"
        if (v === "__min__") return name + ": lowest allowed"
        if (s && s.unit === "MHz") return name + ": " + (Number(v) / 1000).toFixed(1) + " GHz"
        if (typeof v === "boolean") return name + ": " + (v ? "on" : "off")
        return name + ": " + v + (s && s.unit ? " " + s.unit : "")
    }
    function lines(p) {
        const out = Object.keys(p.settings || {}).slice(0, 8).map(k => valueLabel(k, p.settings[k]))
        if (p.fans) out.push("Fan curves: " + (p.fans === "reset" ? "factory" : "saved"))
        if (p.fans_preset) out.push("Fan curves: " + p.fans_preset + " preset")
        return out
    }

    // backup
    function exportFile() {
        client.call(page, "GET", "/backup", {}, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); return }
            const day = new Date().toISOString().slice(0, 10)
            const saved = files.saveDownload("coolpilot-settings-" + day + ".json", JSON.stringify(r, null, 2) + "\n")
            if (saved.error) window.toast(saved.error, "bad"); else window.toast("Settings saved to " + saved.path, "good")
        })
    }
    function readBackup() {
        const f = files.read(pathField.text)
        fileError = f.error || ""
        if (f.error) return
        let data
        try { data = JSON.parse(f.text) } catch (e) { fileError = "That file isn't a CoolPilot settings file"; return }
        client.call(page, "POST", "/backup/inspect", { data: data }, (r, error) => {
            if (error !== "") { fileError = error; return }
            backupData = data; backupInfo = r
            parts = ["profiles", "stability", "preferences"]
            pickSheet.close()
            restoreSheet.open()
        })
    }
    function restore() {
        busy = true
        client.call(page, "POST", "/backup/restore", { data: backupData, parts: parts }, (r, error) => {
            busy = false
            if (error !== "") { window.toast(error, "bad"); return }
            const failed = Fmt.summarize(r.results, []).failed
            if (failed.length) window.toast("Restored, but some settings failed — " + failed.join("; "), "bad")
            else window.toast(r.warnings.length ? "Settings restored (" + r.warnings.length + (r.warnings.length > 1 ? " notes" : " note") + " — see below)" : "Settings restored", "good")
            if (r.warnings.length) { const n = Object.assign({}, backupInfo); n.warnings = r.warnings; backupInfo = n } else restoreSheet.close()
            profiles.refresh(); store.refresh()
        })
    }
    function togglePart(id, on) { parts = on ? parts.concat([id]) : parts.filter(x => x !== id) }

    Sheet {
        id: deleteSheet
        title: "Delete profile “" + page.deleting + "”?"
        sheetWidth: 440
        onClosed: page.deleting = ""
        Words { text: "This can't be undone."; color: theme.dim; Layout.fillWidth: true }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            AppButton { text: "Cancel"; onClicked: deleteSheet.close() }
            AppButton { text: "Delete"; danger: true; onClicked: { const n = page.deleting; deleteSheet.close(); page.run("DELETE", "/profiles/" + encodeURIComponent(n), {}, "Deleted") } }
        }
    }
    // the file to restore: its place is typed, there is no file dialog
    Sheet {
        id: pickSheet
        title: "Import settings from a file"
        sheetWidth: 520
        onAboutToShow: { page.fileError = ""; pathField.text = "" }
        onOpened: pathField.forceActiveFocus()
        Words { text: "Type where the file is."; color: theme.dim; Layout.fillWidth: true }
        Field { id: pathField; placeholderText: "~/Downloads/coolpilot-settings.json"; font.family: monoFont; Accessible.name: "Path of the file"; onAccepted: page.readBackup() }
        Words { visible: page.fileError !== ""; text: page.fileError; color: theme.bad; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            AppButton { text: "Cancel"; onClicked: pickSheet.close() }
            AppButton { text: "Continue"; primary: true; onClicked: page.readBackup() }
        }
    }
    Sheet {
        id: restoreSheet
        title: "Restore settings from this file?"
        sheetWidth: 600
        readonly property var i: page.backupInfo || ({ profiles: [], warnings: [] })
        Words {
            Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.dim; font.pixelSize: 13
            text: "Exported " + (restoreSheet.i.exported ? Fmt.dateTime(restoreSheet.i.exported) : "at an unknown time") + (restoreSheet.i.device ? " on " + restoreSheet.i.device : "") + "."
                  + (restoreSheet.i.device && restoreSheet.i.device !== restoreSheet.i.this_device ? " This laptop is " + restoreSheet.i.this_device + " — values will be fitted to its limits." : "")
        }
        Repeater {
            model: page.partList.length
            delegate: SettingRow {
                id: part
                required property int index
                readonly property var p: page.partList[index]
                label: p.label
                help: p.id === "profiles" ? (restoreSheet.i.profiles.length ? restoreSheet.i.profiles.join(", ") : "none in the file")
                      : p.id === "stability" ? (restoreSheet.i.stability_items ? restoreSheet.i.stability_items + " changed item" + (restoreSheet.i.stability_items > 1 ? "s" : "") : "recommended values")
                      : p.hint + (restoreSheet.i.stability_on !== undefined ? " · Stability mode " + (restoreSheet.i.stability_on ? "on" : "off") : "")
                Toggle { on: page.parts.indexOf(part.p.id) >= 0; text: part.p.label; onClicked: page.togglePart(part.p.id, !on) }
            }
        }
        Banner {
            visible: restoreSheet.i.warnings.length > 0
            Words { width: parent.width; text: "Notes: " + restoreSheet.i.warnings.join(" · "); color: theme.foreground; wrapMode: Text.Wrap; elide: Text.ElideNone }
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            AppButton { text: "Cancel"; onClicked: restoreSheet.close() }
            AppButton { text: page.busy ? "Restoring…" : "Restore and apply"; primary: true; enabled: !page.busy && page.parts.length > 0; busy: page.busy; onClicked: page.restore() }
        }
    }

    ColumnLayout {
        width: parent.width
        spacing: 14

        Card {
            title: "Save current settings as a profile"
            subtitle: "Captures every setting on every page, plus fan curves."
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Field { id: nameField; Layout.maximumWidth: 260; placeholderText: "Name (e.g. Uni lectures)"; maximumLength: 40; Accessible.name: "Profile name" }
                Field { id: descField; placeholderText: "Description (optional)"; maximumLength: 200; Accessible.name: "Description" }
                AppButton {
                    text: "Save"; primary: true; enabled: nameField.text.trim() !== ""
                    onClicked: { const n = nameField.text.trim(); page.run("POST", "/profiles", { name: n, description: descField.text }, "Saved “" + n + "”"); nameField.text = ""; descField.text = "" }
                }
            }
        }

        GridLayout {
            Layout.fillWidth: true
            columns: page.width > 900 ? 2 : 1
            columnSpacing: 14; rowSpacing: 14
            Repeater {
                model: page.info ? page.info.profiles.length : 0
                delegate: Card {
                    id: card
                    required property int index
                    readonly property var p: page.info.profiles[index]
                    title: p.name
                    subtitle: p.description || ""
                    accented: p.active
                    objectName: "profile-" + p.name
                    Row {
                        spacing: 6
                        visible: card.p.builtin || card.p.active
                        Badge { visible: card.p.builtin; text: "built-in" }
                        Badge { visible: card.p.active; text: "active"; tone: "good" }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Repeater {
                            model: page.lines(card.p).length
                            delegate: Words { required property int index; text: page.lines(card.p)[index]; color: theme.body; font.pixelSize: 13; Layout.fillWidth: true }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        AppButton { text: "Apply"; primary: true; onClicked: page.run("POST", "/profiles/" + encodeURIComponent(card.p.name) + "/apply", {}, card.p.name + " applied") }
                        Words { text: "Apply at boot"; color: theme.dim; font.pixelSize: 13; elide: Text.ElideNone }
                        Toggle {
                            on: card.p.boot
                            text: "Apply " + card.p.name + " at boot"
                            onClicked: page.run("POST", "/profiles/" + encodeURIComponent(card.p.name) + "/boot", { enabled: !on }, on ? "No profile at boot" : card.p.name + " will apply at every boot")
                        }
                        Item { Layout.fillWidth: true }
                        AppButton { visible: !card.p.builtin; text: "Delete"; danger: true; onClicked: { page.deleting = card.p.name; deleteSheet.open() } }
                    }
                }
            }
        }

        Card {
            objectName: "backup"
            title: "Backup & restore"
            subtitle: "Save all your CoolPilot settings to one file — for after a reinstall, on another Linux distro, or on another laptop."
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AppButton { text: "Export settings"; primary: true; onClicked: page.exportFile() }
                AppButton { text: "Import from a file…"; onClicked: pickSheet.open() }
                Item { Layout.fillWidth: true }
            }
            Words {
                Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.dim; font.pixelSize: 12
                text: "The file includes your warranty details and repair-report notes, so keep it private. Values are fitted to what the firmware allows when they're applied, so a file from another laptop is safe to import."
            }
        }
    }
}
