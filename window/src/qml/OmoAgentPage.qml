import QtQuick
import QtQuick.Layouts
import CoolPilot

// Sets up Omo Agent, the local LLM (frontend/src/features/omo-agent/OmoAgentPage.tsx). Its URL stays /omega-agent.
ScrollPage {
    id: page
    readonly property bool shown: window.page === "omega-agent"
    readonly property var st: omo.data
    readonly property bool running: !!st && st.setup === "running"
    readonly property bool ready: !!st && st.engine && st.app && st.model
    property string variant: "fast"
    property bool cpu: false
    property bool busy: false
    readonly property var variants: ["fast", "quality", "both", "none"]
    readonly property var variantLabels: ({ fast: "Fast", quality: "Quality", both: "Both", none: "No model" })
    readonly property var variantGb: ({ fast: 24, quality: 31, both: 44, none: 0 })
    // The installer's model choices (install.sh --model). Speeds were measured on this laptop (RTX 4060 8 GB, 16 GB RAM).
    readonly property var differences: [["fast", "IQ2_XS", "24 GB", "about 31 tok/s", "slightly lower"], ["quality", "IQ3_S", "31 GB", "about 11 tok/s", "best"],
                                        ["both", "both", "44 GB (one 11.5 GB file is shared)", "switch in the app", "your pick"]]

    Poller { id: omo; path: "/omega-agent"; interval: page.running ? 2000 : 10000; active: page.shown }

    function gb(n) { return n === null || n === undefined ? "" : (n / 1e9).toFixed(1) + " GB" }
    function act(path, body, message) {
        busy = true
        client.call(page, "POST", path, body, (r, error) => {
            busy = false
            if (error !== "") { window.toast(error, "bad"); return }
            window.toast(message, "good")
            omo.refresh()
        })
    }
    function makeDefault(m) {
        act("/omega-agent/default", { path: m.path }, m.name + (page.st.service ? " is the default: it loads the next time Omo Agent starts" : " is the default"))
    }
    function yes(label, on, off) { return { text: label + ": " + (on ? "yes" : "no"), tone: on ? "good" : off } }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.st; text: omo.error !== "" ? omo.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.st
            title: "Omo Agent"
            subtitle: "Local LLM engine. Sets up CUDA, builds Omo Agent, optionally downloads a Qwen model, and installs the Omo Agent window and menu entry."
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Badge { visible: page.running; text: "setting up…"; tone: "warn" }
                Badge { visible: !page.running && !!page.st && page.st.setup === "ok"; text: "last setup finished"; tone: "good" }
                Badge { visible: !page.running && !!page.st && page.st.setup === "failed"; text: "last setup failed"; tone: "bad" }
            }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: page.st ? 5 : 0
                    delegate: Badge {
                        required property int index
                        readonly property var b: [page.yes("NVIDIA driver", page.st.nvidia, "info"), page.yes("CUDA toolkit", page.st.cuda, page.st.nvidia ? "warn" : "info"),
                                                  page.yes("Engine built", page.st.engine, "warn"), page.yes("Default model", page.st.model, "warn"),
                                                  page.yes("Omo Agent app", page.st.app, "warn")][index]
                        text: b.text; tone: b.tone
                    }
                }
                Badge { text: page.st && page.st.service ? "running now" : "not running"; tone: page.st && page.st.service ? "good" : "info" }
            }
            Banner {
                visible: !!page.st && !page.st.installer
                tone: "warn"
                Words { text: "No local installer found: Set up will download it from GitHub (ahmad-el-abdallah/omo-agent)."; color: theme.foreground }
            }
        }

        Card {
            visible: !!page.st
            title: "Models"
            subtitle: "Installed in ~/omo-models. The default is the one the Omo Agent window opens with; switch any time in the window's model picker."
            Words { visible: !!page.st && page.st.models.length === 0; text: "No model installed yet: pick one under Set up below."; color: theme.dim }
            Repeater {
                model: page.st ? page.st.models.length : 0
                delegate: RowLayout {
                    id: modelRow
                    required property int index
                    readonly property var m: page.st.models[index]
                    Layout.fillWidth: true
                    spacing: 12
                    Words { text: modelRow.m.name; color: theme.foreground; Layout.fillWidth: true }
                    Words { text: page.gb(modelRow.m.bytes); color: theme.dim; Layout.preferredWidth: 80 }
                    Row {
                        spacing: 6
                        Layout.preferredWidth: 150
                        Badge { visible: modelRow.m.default; text: "default"; tone: "good" }
                        Badge { visible: modelRow.m.running; text: "running now"; tone: "info" }
                    }
                    AppButton { objectName: "make-default-" + modelRow.index; visible: !modelRow.m.default; text: "Make default"; enabled: !page.busy; onClicked: page.makeDefault(modelRow.m) }
                }
            }
        }

        Card {
            visible: !!page.st
            title: "Set up or repair"
            subtitle: "Opens a terminal so it can ask for your password. Safe to run again: it only does what is missing."
            SettingRow {
                label: "Qwen4-35B-A3B Uncensored model to download"
                help: "From Hugging Face, resumable and checksum-verified. A model already on disk is left untouched."
                Segmented { options: page.variants; labels: page.variantLabels; current: page.variant; locked: page.running; onPicked: (v) => page.variant = v }
            }
            Table {
                columns: ["", "Quant", "Download", "Speed on this laptop", "Quality"]
                widths: [1, 1, 2, 1.5, 1.2]
                rows: page.differences.map(d => [{ text: page.variantLabels[d[0]], tone: "" }, d[1], d[2], d[3], d[4]])
            }
            SettingRow {
                label: "CPU only"; help: "Skip the NVIDIA/CUDA check and build for the CPU."
                Toggle { on: page.cpu; text: "CPU only"; enabled: !page.running; onClicked: page.cpu = !page.cpu }
            }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                AppButton {
                    objectName: "omo-setup"
                    text: page.running ? "Setup running…" : page.ready ? "Repair / update" : "Set up Omo Agent"
                    primary: true; enabled: !page.running && !page.busy
                    onClicked: setupSheet.open()
                }
                AppButton { text: "Open Omo Agent"; enabled: !!page.st && page.st.app && !page.busy; hint: page.st && page.st.app ? "" : "Run Set up first"; onClicked: page.act("/omega-agent/open", {}, "Opening Omo Agent") }
            }
            Banner {
                visible: !!page.st && page.st.setup === "failed"
                tone: "bad"
                Words { text: "The last setup did not finish. See the log below, then try again."; color: theme.foreground }
            }
            Console { visible: !!page.st && page.st.log_tail.length > 0; text: page.st ? page.st.log_tail.slice(-14).join("\n") : "" }
        }
    }

    Confirm {
        id: setupSheet
        title: "Set up Omo Agent?"
        okText: "Open terminal and start"
        body: "A terminal window opens on your desktop and runs the installer. It may ask for your password (to install packages and CUDA), and the build takes about 10 to 20 minutes."
        onAccepted: page.act("/omega-agent/setup", { variant: page.variant, cpu: page.cpu }, "Setup opened in a terminal")
        Words {
            Layout.fillWidth: true; wrapMode: Text.Wrap; elide: Text.ElideNone; color: theme.body
            text: page.variant === "none" ? "No model will be downloaded."
                : "It will also download the " + page.variantLabels[page.variant] + " model" + (page.variant === "both" ? "s" : "") + " (up to " + page.variantGb[page.variant]
                  + " GB) unless " + (page.variant === "both" ? "they are" : "it is") + " already on this machine."
        }
    }
}
