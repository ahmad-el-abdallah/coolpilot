import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Vms.js" as Vms

// VirtualBox's machines: sets up Kali and Windows, starts and stops them, and changes their settings and screens.
ScrollPage {
    id: page
    readonly property bool shown: window.page === "vms"
    readonly property var st: vms.data
    readonly property var job: st ? st.job : null
    readonly property bool making: !!job && job.state === "running"
    readonly property bool installing: !!st && st.setup === "running"
    readonly property bool working: !!st && st.available && st.driver
    readonly property var machines: st && st.machines ? st.machines : []
    readonly property var unsafe: machines.filter(m => m.off && !m.protected)
    property string opened           // the machine whose settings are open
    property var details: null
    property string busyWith         // the machine something is being done to
    property bool asking: false

    Poller { id: vms; path: "/vms"; interval: page.making || page.installing ? 2000 : 4000; active: page.shown }

    onMakingChanged: if (!making && job && job.state === "ok") window.toast(job.name + " is ready", "good")

    function post(path, body, message, refused) {
        client.call(page, "POST", path, body, (r, error) => {
            busyWith = ""
            asking = false
            if (error !== "") { window.toast(error, "bad"); if (refused) refused() }
            else if (message !== "") window.toast(message, "good")
            vms.refresh()
            if (opened !== "") loadDetails(opened)
        })
    }
    function loadDetails(id) { client.call(page, "GET", "/vms/" + id, {}, (r, error) => { if (opened === id) details = error === "" ? r : null }) }
    function toggle(id) {
        opened = opened === id ? "" : id
        details = null
        if (opened !== "") loadDetails(id)
    }
    function protectAll() { for (const m of unsafe) post("/vms/" + m.id + "/settings", { frontend: "separate" }, m.name + " is protected") }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.st; text: vms.error !== "" ? vms.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.st && !page.working
            title: page.st && page.st.available ? "VirtualBox needs a repair" : "Install VirtualBox"
            Paragraph {
                Layout.fillWidth: true
                text: !page.st ? "" : page.st.available ? "Its kernel module isn't loaded, so no machine can start. This happens after a kernel update: restart the computer first. If that doesn't help, repair it here. With Secure Boot on, the module also has to be signed."
                    : page.st.install_command !== "" ? "This page uses VirtualBox. It can be installed from your distribution's packages; a terminal opens and asks for your password."
                    : "This page uses VirtualBox, and your distribution's packages don't have it. Get it from virtualbox.org; this page then finds it by itself."
            }
            Console { visible: !!page.st && page.st.install_command !== ""; text: page.st ? page.st.install_command : "" }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                AppButton {
                    objectName: "vbox-setup"
                    visible: !!page.st && page.st.install_command !== ""
                    text: page.installing ? "Running in the terminal…" : page.st && page.st.available ? "Repair VirtualBox" : "Install VirtualBox"
                    primary: true; busy: page.installing; enabled: !page.installing && !page.asking
                    onClicked: { page.asking = true; page.post("/vms/setup", {}, "Opened in a terminal") }
                }
                AppButton { visible: !!page.st && page.st.install_command !== ""; text: "Copy the command"; onClicked: { files.copy(page.st.install_command); window.toast("Copied", "good") } }
                AppButton { text: "Open virtualbox.org"; glyph: "external"; flat: true; onClicked: client.openInBrowser(Vms.DOWNLOADS_PAGE) }
            }
            Banner {
                visible: !!page.st && page.st.setup === "failed"
                tone: "bad"
                Words { text: "The last try didn't finish. The terminal said why."; color: theme.foreground }
            }
        }

        Banner {
            visible: !!page.st && !!page.st.error
            tone: "bad"
            Paragraph { width: Math.min(implicitWidth, parent.width); text: page.st && page.st.error ? page.st.error : ""; color: theme.foreground }
        }

        Card {
            objectName: "vm-job"
            visible: page.making || (!!page.job && page.job.state === "failed")
            accented: page.making
            title: page.making ? "Setting up " + page.job.name : page.job ? page.job.name + " was not set up" : ""
            RowLayout {
                visible: page.making
                Layout.fillWidth: true
                spacing: 12
                Words { text: page.job ? page.job.step + (page.job.percent !== null ? "  " + page.job.percent + "%" : "…") : ""; color: theme.foreground; Layout.fillWidth: true }
                AppButton { objectName: "vm-stop"; text: "Stop"; glyph: "stop"; onClicked: page.post("/vms/stop", {}, "Stopping") }
            }
            Rectangle {
                visible: page.making && page.job.percent !== null
                Layout.fillWidth: true
                implicitHeight: 4; radius: 2 * theme.round; color: theme.button
                Rectangle { width: parent.width * (page.job && page.job.percent ? page.job.percent / 100 : 0); height: parent.height; radius: parent.radius; color: theme.accent }
            }
            Paragraph { visible: !page.making; text: page.job ? page.job.error : ""; color: theme.body; Layout.fillWidth: true }
        }

        Banner {
            visible: page.unsafe.length > 0
            Paragraph { width: Math.min(implicitWidth, parent.width); text: page.unsafe.map(m => m.name).join(", ") + (page.unsafe.length === 1 ? " runs" : " run") + " inside VirtualBox's window: when the window crashes, everything in the machine is lost."; color: theme.foreground; font.pixelSize: 13 }
            AppButton { objectName: "vm-protect"; text: "Protect"; onClicked: page.protectAll() }
        }

        Repeater {
            model: page.machines.length
            delegate: VmCard {
                id: machine
                required property int index
                m: page.machines[index] || ({})
                host: page.st && page.st.host ? page.st.host : ({})
                installers: page.st && page.st.installers ? page.st.installers : []
                opened: page.opened !== "" && page.opened === m.id
                details: opened ? page.details : null
                busy: page.busyWith === m.id && m.id !== undefined
                onToggled: page.toggle(m.id)
                onAsked: (what, body, message) => {
                    page.busyWith = m.id
                    page.post("/vms/" + m.id + "/" + what, body, message, () => machine.settingsRefused())
                }
            }
        }

        VmCreate {
            objectName: "vm-create"
            visible: page.working
            st: page.working ? page.st : null
            locked: page.making || page.asking
            onMake: (body) => { page.asking = true; page.contentY = 0; page.post("/vms/create", body, "") }
        }

        Card {
            visible: page.working
            title: "VirtualBox"
            subtitle: page.st && page.st.version ? "Version " + page.st.version : ""
            SettingRow {
                label: "Protect every machine by default"
                help: "Also for machines made or started in VirtualBox itself, unless a machine says otherwise."
                Toggle { objectName: "vm-protect-new"; on: !!page.st && page.st.protect_new === true; text: "Protect every machine by default"; onClicked: page.post("/vms/protect", { on: !on }, on ? "New machines run the normal way" : "New machines are protected") }
            }
            Flow {
                Layout.fillWidth: true
                AppButton { text: "Open VirtualBox"; glyph: "external"; hint: "For everything this page doesn't have"; onClicked: page.post("/vms/manager", {}, "Opening VirtualBox") }
            }
        }
    }
}
