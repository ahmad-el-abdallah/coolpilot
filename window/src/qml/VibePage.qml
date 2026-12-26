import QtQuick
import QtQuick.Layouts
import CoolPilot

// Sets up Vibe, the desktop app for code projects (frontend/src/features/vibe/VibePage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "vibe"
    readonly property var st: vibe.data
    readonly property bool running: !!st && st.setup === "running"
    readonly property var app: st ? st.app : null
    property var typed: null           // what is being typed in the folder box; null: the folder Vibe uses now
    property bool icon: true
    property bool source: true
    property bool busy: false
    readonly property string folder: typed !== null ? typed : (st ? st.folder : "")

    // Every 2 s while the installer runs in its terminal, otherwise now and then.
    Poller { id: vibe; path: "/vibe"; interval: page.running ? 2000 : 10000; active: page.shown }

    function act(path, body, message) {
        busy = true
        client.call(page, "POST", path, body, (r, error) => {
            busy = false
            if (error !== "") { window.toast(error, "bad"); return }
            window.toast(message, "good")
            vibe.refresh()
        })
    }
    function yesNo(label, on) { return label + ": " + (on ? "yes" : "no") }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.st; text: vibe.error !== "" ? vibe.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.st
            RowLayout {
                Layout.fillWidth: true
                spacing: 16
                Image { source: "qrc:/vibe.svg"; sourceSize: Qt.size(96, 96); width: 48; height: 48; Layout.alignment: Qt.AlignTop }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    RowLayout {
                        spacing: 8
                        Heading { text: "Vibe"; font.pixelSize: 18 }
                        Badge {
                            objectName: "vibe-state"
                            text: page.running ? "setting up…" : page.st && page.st.setup === "failed" ? "last setup failed" : page.app ? "installed" : "not set up"
                            tone: page.running ? "warn" : page.st && page.st.setup === "failed" ? "bad" : page.app ? "good" : "info"
                        }
                    }
                    Words { text: "A desktop app for your code projects: all your GitHub repositories, cloned into one folder."; color: theme.dim; font.pixelSize: 12; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
                }
            }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Badge { text: page.yesNo("Vibe folder", !!page.st && page.st.folder_exists); tone: page.st && page.st.folder_exists ? "good" : "warn" }
                Badge { text: page.yesNo("Folder icon", !!page.st && page.st.folder_icon); tone: page.st && page.st.folder_icon ? "good" : "warn" }
                Badge { text: page.yesNo("Git", !!page.st && page.st.git); tone: page.st && page.st.git ? "good" : "warn" }
                Badge { text: page.yesNo("GitHub CLI", !!page.st && page.st.gh); tone: page.st && page.st.gh ? "good" : "warn" }
                Badge { text: "GitHub account: " + (page.st && page.st.account ? "connected as " + page.st.account : "not connected"); tone: page.st && page.st.account ? "good" : "info" }
                Badge { text: page.yesNo("Vibe app", !!page.app); tone: page.app ? "good" : "warn" }
            }
        }

        Card {
            visible: !!page.st
            title: "Set up or repair"
            subtitle: "Opens a terminal so it can ask for your password. Safe to run again: it only does what is missing."
            SettingRow {
                label: "Vibe folder"; help: "New clones go here. An existing folder is kept as it is."
                Field {
                    objectName: "vibe-folder"
                    Layout.maximumWidth: 360
                    enabled: !page.running
                    text: page.folder
                    inputMethodHints: Qt.ImhNoPredictiveText
                    onTextEdited: page.typed = text
                }
            }
            SettingRow {
                label: "Folder icon"
                help: "Shows the Vibe icon in your file manager. " + (page.st && page.st.file_managers.length
                      ? "Found on this computer: " + page.st.file_managers.join(", ") + "." : "No file manager Vibe knows was found on this computer.")
                Toggle { on: page.icon; text: "Folder icon"; enabled: !page.running; onClicked: page.icon = !page.icon }
            }
            SettingRow {
                label: "GitHub CLI"; help: "Needed to sign in and clone. Installed with your package manager if it is missing."
                Words { text: page.st && page.st.gh ? "Installed" : "Will be installed"; color: theme.dim }
            }
            SettingRow {
                label: "Vibe app"
                help: "Downloaded from github.com/ahmad-el-abdallah/vibe and added to your app menu. Runs with " + (page.app ? page.app.command : "vibe") + " in a terminal."
                Words { text: page.app ? "Version " + (page.app.version || "unknown") + ", " + (page.app.bytes / 1e6).toFixed(1) + " MB" : "Will be installed"; color: theme.dim }
            }
            SettingRow {
                label: "Vibe's own code"
                help: page.st && page.st.source ? "It is in ~/Documents/vibe and stays as it is." : "Also keep the code in ~/Documents/vibe, to read or change it."
                Words { visible: !!page.st && page.st.source; text: "Already there"; color: theme.dim }
                Toggle { visible: !!page.st && !page.st.source; on: page.source; text: "Vibe's own code"; enabled: !page.running; onClicked: page.source = !page.source }
            }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                AppButton {
                    objectName: "vibe-setup"
                    text: page.running ? "Setup running…" : page.app ? "Repair or update" : "Set up Vibe"
                    primary: true
                    enabled: !page.running && !page.busy && page.folder.trim() !== ""
                    onClicked: page.act("/vibe/setup", { folder: page.folder, folder_icon: page.icon, source: page.source }, "Setup opened in a terminal")
                }
                AppButton { text: "Open Vibe"; enabled: !!page.app && !page.busy; hint: page.app ? "" : "Set up Vibe first"; onClicked: page.act("/vibe/open", {}, "Opening Vibe") }
                AppButton { objectName: "vibe-remove"; text: "Remove"; enabled: !!page.app && !page.running && !page.busy; hint: page.app ? "Your projects stay" : "Vibe is not installed"; onClicked: removeSheet.open() }
            }
            Banner {
                visible: !!page.st && page.st.setup === "failed"
                tone: "bad"
                Words { text: "The last setup did not finish. The log below says why. Then try again."; color: theme.foreground }
            }
        }

        Card {
            visible: !!page.st && page.st.log_tail.length > 0
            title: page.running ? "Setup" : "Last setup"
            Console { text: page.st ? page.st.log_tail.join("\n") : "" }
        }
    }

    Confirm {
        id: removeSheet
        title: "Remove Vibe?"
        okText: "Remove Vibe"; danger: true
        body: "This removes the app, its menu entry and its icons. Your projects stay: nothing in " + (page.st ? page.st.folder : "") + " is touched."
        onAccepted: page.act("/vibe/remove", {}, "Vibe is removed. Your projects stay where they are.")
        Words { text: "Git, the GitHub CLI and your GitHub sign-in stay too."; color: theme.dim; font.pixelSize: 12; Layout.fillWidth: true }
    }
}
