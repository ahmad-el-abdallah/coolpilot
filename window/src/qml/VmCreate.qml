import QtQuick
import QtQuick.Layouts
import "Vms.js" as Vms

// The form for a new machine. Kali and Windows come with the settings that are known to work; all of them can change.
Card {
    id: form
    property var st: null
    property bool locked: false
    property string preset: "kali"
    property var values: ({})
    property string iso
    property string user
    signal make(var body)
    readonly property var host: st && st.host ? st.host : ({})
    readonly property var files: st && st.installers ? st.installers : []
    readonly property string path: typed.text.trim() !== "" ? typed.text.trim() : iso
    readonly property bool ready: label.text.trim() !== "" && (preset === "kali" || path !== "") && (preset !== "windows" || (user !== "" && password.text !== ""))
    title: "Set up a new machine"
    subtitle: "With the settings that keep it from crashing."

    function choose(name) {
        preset = name
        values = Object.assign({ adapter: st.host.adapter }, st.presets[name])
        label.text = Vms.freeName(values.name, st.machines)
        iso = Vms.guessIso(name, files)
        typed.clear()
    }
    function set(key, value) {
        const next = Object.assign({}, values)
        next[key] = value
        values = next
    }
    // The first answer fills the form in; later ones leave what was changed alone.
    onStChanged: if (st && st.presets && values.memory === undefined) { user = st.host.user || ""; choose(preset) }
    onFilesChanged: if (iso === "" && values.memory !== undefined) iso = Vms.guessIso(preset, files)

    Segmented {
        objectName: "vm-preset"
        options: ["kali", "windows", "other"]; labels: ({ kali: "Kali Linux", windows: "Windows 10", other: "Another system" }); current: form.preset; locked: form.locked
        onPicked: (v) => form.choose(v)
    }
    Paragraph {
        Layout.fillWidth: true; color: theme.dim; font.pixelSize: 13
        text: form.preset === "kali" ? "Opens Kali's installer in a new machine: choose Graphical install and follow it. User name and password are asked there."
            : form.preset === "windows" ? "Windows installs by itself, with VirtualBox's drivers, and signs in by itself from then on. Takes 5 to 15 minutes. It isn't activated: that needs your own licence. Windows 11 works too, with its installer."
            : "Any other system, from its installer (an .iso file)."
    }
    SettingRow { label: "Name"; Field { id: label; objectName: "vm-new-name"; Layout.maximumWidth: 320; enabled: !form.locked; Accessible.name: "Name" } }
    SettingRow {
        label: "Installer"
        help: form.preset === "kali" ? "The newest one is downloaded from kali.org and checked if you have none." : "The .iso files in your Downloads folder are listed."
        Select {
            objectName: "vm-iso"
            enabled: !form.locked && typed.text.trim() === ""
            options: (form.preset === "kali" ? [""] : []).concat(form.files.map(f => f.path)); current: form.iso
            labels: form.files.reduce((all, f) => { all[f.path] = f.name; return all }, { "": "Download the newest (about 5 GB)" })
            custom: options.length ? "Choose a file" : "No .iso file in Downloads"
            onPicked: (v) => form.iso = v
        }
        AppButton { visible: form.preset === "windows"; text: "Get it from Microsoft"; glyph: "external"; hint: "Save it in Downloads and it appears here"; onClicked: client.openInBrowser(Vms.WINDOWS_PAGE) }
        Field { id: typed; objectName: "vm-iso-path"; Layout.maximumWidth: 320; placeholderText: "Or the full path of another .iso file"; enabled: !form.locked; Accessible.name: "Path of the installer" }
    }
    SettingRow {
        visible: form.preset === "windows"
        label: "User name"
        Field { objectName: "vm-user"; Layout.maximumWidth: 320; text: form.user; onTextEdited: form.user = text; enabled: !form.locked; Accessible.name: "User name" }
    }
    SettingRow {
        visible: form.preset === "windows"
        label: "Password"; help: "It is kept inside the machine for the automatic sign-in, so don't use one of yours."
        Field { id: password; objectName: "vm-password"; Layout.maximumWidth: 320; echoMode: reveal.on ? TextInput.Normal : TextInput.Password; enabled: !form.locked; Accessible.name: "Password" }
        RowLayout { spacing: 8; Toggle { id: reveal; text: "Show the password"; onClicked: on = !on } Words { text: "Show it"; color: theme.dim; font.pixelSize: 12 } }
    }
    VmSettings { values: form.values; host: form.host; locked: form.locked; onChanged: (key, value) => form.set(key, value) }
    SettingRow {
        label: "Disk"; help: "The most it can use: the file starts small and grows. " + (form.host.disk_free ? Vms.bytes(form.host.disk_free) + " are free." : "")
        ValueSlider {
            objectName: "vm-disk"
            from: 10; to: 500; stepSize: 5; value: form.values.disk_gb || 40; format: (v) => v + " GB"; locked: form.locked
            onCommitted: (v) => form.set("disk_gb", v)
        }
    }
    Flow {
        Layout.fillWidth: true
        spacing: 8
        AppButton {
            objectName: "vm-make"
            text: "Set up " + (form.preset === "kali" ? "Kali Linux" : form.preset === "windows" ? "Windows" : "it"); primary: true; busy: form.locked; enabled: form.ready && !form.locked
            onClicked: {
                const v = form.values
                const body = { preset: form.preset, name: label.text.trim(), iso: form.path, memory: v.memory, cpus: v.cpus, disk_gb: v.disk_gb, vram: v.vram, audio: v.audio, network: v.network, adapter: v.adapter || "", frontend: v.frontend }
                if (form.preset === "windows") { body.user = form.user.trim(); body.password = password.text }
                form.make(body)
            }
        }
        AppButton { text: "Back to the recommended settings"; flat: true; enabled: !form.locked; onClicked: form.choose(form.preset) }
    }
}
