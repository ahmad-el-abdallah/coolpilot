import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Format.js" as Fmt

// What this laptop is, and its warranty (frontend/src/features/system/SystemPage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "system"
    readonly property var s: systemState.data
    readonly property var w: s ? s.warranty : null
    property bool editing: false
    readonly property string checker: "https://www.asus.com/support/warranty-status-inquiry/"
    readonly property real daysLeft: w ? Math.ceil((new Date(w.end).getTime() - Date.now()) / 86400000) : 0

    Poller { id: systemState; path: "/system"; interval: 30000; active: page.shown }

    function dateOk(t) { return /^\d{4}-\d{2}-\d{2}$/.test(t) && !isNaN(new Date(t).getTime()) }
    function saveWarranty(body, message) {
        client.call(page, "POST", "/system/warranty", body, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); systemState.refresh(); return }
            systemState.put(r)
            editing = false
            window.toast(message, "good")
        })
    }
    function uptime() { return s.uptime_min < 60 ? s.uptime_min + " min" : (s.uptime_min / 60).toFixed(1) + " h" }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.s; text: systemState.error !== "" ? systemState.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            id: warranty
            visible: !!page.s
            objectName: "warranty"
            title: "Warranty"
            subtitle: "Stored only on this laptop."
            Words {
                Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.dim; font.pixelSize: 12
                text: "Copy the details from ASUS's warranty checker (serial: " + (page.s && page.s.serial ? page.s.serial : "see the sticker under the laptop") + ")."
            }
            AppButton { text: "Open ASUS's warranty checker"; glyph: "external"; flat: true; onClicked: client.openInBrowser(page.checker) }

            // showing it
            ColumnLayout {
                visible: !page.editing
                Layout.fillWidth: true
                spacing: 8
                RowLayout {
                    visible: !!page.w
                    spacing: 8
                    Badge { text: page.daysLeft > 0 ? "Active" : "Expired"; tone: page.daysLeft > 0 ? "good" : "bad" }
                    Badge { visible: !!page.w && !!page.w.territory; text: page.w && page.w.territory ? page.w.territory : ""; tone: "info" }
                    Words {
                        Layout.fillWidth: true
                        color: theme.foreground
                        text: page.w ? (page.w.start || "?") + " → " + page.w.end + " (" + (page.daysLeft > 0 ? page.daysLeft + " days left" : "expired") + ")" : ""
                    }
                }
                Words { visible: !!page.w && !!page.w.note; text: page.w && page.w.note ? page.w.note : ""; color: theme.dim; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
                Words { visible: !page.w; text: "No warranty info yet. Look it up with your serial and press “Add”."; color: theme.dim; Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone }
                AppButton { text: page.w ? "Edit" : "Add"; onClicked: { startField.text = page.w && page.w.start ? page.w.start : ""; endField.text = page.w ? page.w.end : ""; territoryField.text = page.w && page.w.territory ? page.w.territory : ""; noteField.text = page.w && page.w.note ? page.w.note : ""; page.editing = true } }
            }
            // changing it
            ColumnLayout {
                visible: page.editing
                Layout.fillWidth: true
                spacing: 8
                SettingRow { label: "Start"; help: "Year-month-day, such as 2025-03-14"; Field { id: startField; placeholderText: "YYYY-MM-DD"; Layout.maximumWidth: 200; Accessible.name: "Warranty start" } }
                SettingRow { label: "End"; Field { id: endField; placeholderText: "YYYY-MM-DD"; Layout.maximumWidth: 200; Accessible.name: "Warranty end"; color: text === "" || page.dateOk(text) ? theme.foreground : theme.bad } }
                SettingRow { label: "Territory"; Field { id: territoryField; placeholderText: "e.g. International"; maximumLength: 120; Layout.maximumWidth: 320; Accessible.name: "Territory" } }
                SettingRow { label: "Note"; Field { id: noteField; placeholderText: "e.g. service center phone / email"; maximumLength: 120; Layout.maximumWidth: 320; Accessible.name: "Note" } }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    AppButton {
                        text: "Save"; primary: true
                        enabled: page.dateOk(endField.text) && (startField.text === "" || page.dateOk(startField.text))
                        onClicked: page.saveWarranty({ start: startField.text, end: endField.text, territory: territoryField.text, note: noteField.text }, "Warranty saved")
                    }
                    AppButton { text: "Cancel"; flat: true; onClicked: page.editing = false }
                    Item { Layout.fillWidth: true }
                    AppButton { visible: !!page.w; text: "Remove"; danger: true; onClicked: page.saveWarranty({ clear: true }, "Warranty info removed") }
                }
            }
        }

        Card {
            visible: !!page.s
            title: "This laptop"
            Table {
                columns: ["", ""]
                widths: [1, 3]
                rows: page.s ? [["Model", (page.s.vendor || "") + " " + (page.s.model || "")], ["Serial", { text: page.s.serial || "—", mono: true }],
                                ["BIOS", page.s.bios.version + " (" + page.s.bios.date + ")"], ["CPU", page.s.cpu || "—"],
                                ["CPU driver / governor", page.s.cpu_driver + " / " + page.s.governor], ["GPU power state", page.s.gpu_state || "—"],
                                ["Kernel", page.s.kernel], ["Hostname", page.s.hostname], ["Uptime", page.uptime()]] : []
            }
        }
        Card {
            visible: !!page.s
            title: "Features"
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: page.s ? Object.keys(page.s.features).length : 0
                    delegate: Badge {
                        required property int index
                        readonly property string k: Object.keys(page.s.features)[index]
                        text: k.replace(/_/g, " ") + ": " + (page.s.features[k] ? "yes" : "no")
                        tone: page.s.features[k] ? "good" : ""
                    }
                }
            }
        }
    }
}
