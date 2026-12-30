import QtQuick
import QtQuick.Controls.Basic
import CoolPilot

ApplicationWindow {
    id: window

    property string page: startPage
    readonly property bool mirrored: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool reducedMotion: theme.reducedMotion
    readonly property bool narrow: width < 1060
    readonly property bool keyboardMoved: activeFocusItem !== null && activeFocusItem.focusReason !== undefined
                                          && (activeFocusItem.focusReason === Qt.TabFocusReason || activeFocusItem.focusReason === Qt.BacktabFocusReason)

    // Page ids never change: `coolpilot-window --page` takes them.
    readonly property var sections: [
        { name: "Overview", pages: [{ id: "dashboard", label: "Dashboard", glyph: "dashboard" }] },
        { name: "Power & Performance", pages: [{ id: "stability", label: "Stability mode", glyph: "shield" }, { id: "power", label: "Power & CPU", glyph: "bolt" },
                                                { id: "fans", label: "Fans", glyph: "fan" }, { id: "gpu", label: "GPU", glyph: "chip" }] },
        { name: "Devices & Display", pages: [{ id: "battery", label: "Battery & Display", glyph: "battery" }, { id: "displays", label: "Displays", glyph: "display" },
                                             { id: "input", label: "Input & Keyboard", glyph: "keyboard" }, { id: "workspaces", label: "Workspaces", glyph: "workspaces" },
                                             { id: "nightlight", label: "Night Light", glyph: "moon" }] },
        { name: "Containers & Machines", pages: [{ id: "docker", label: "Docker", glyph: "cube" }, { id: "vms", label: "Virtual machines", glyph: "display" }] },
        { name: "Development", pages: [{ id: "vibe", label: "Set up Vibe", glyph: "code" }] },
        { name: "Local AI", pages: [{ id: "omega-agent", label: "Omo Agent", glyph: "sparkle" }] },
        { name: "System Resources", pages: [{ id: "processes", label: "Processes", glyph: "tool" }] },
        { name: "Privacy & Storage", pages: [{ id: "wipe", label: "Wipe & recover", glyph: "trash" }] },
        { name: "Profiles & Automation", pages: [{ id: "profiles", label: "Profiles & backup", glyph: "menu" }, { id: "alerts", label: "Alerts", glyph: "bell" }] },
        { name: "System", pages: [{ id: "system", label: "System & warranty", glyph: "settings" }] }
    ]
    readonly property var pageList: sections.reduce((all, s) => all.concat(s.pages), [])

    readonly property var pageFiles: ({ dashboard: "DashboardPage.qml", stability: "StabilityPage.qml", power: "PowerPage.qml",
                                          fans: "FansPage.qml", gpu: "GpuPage.qml", battery: "BatteryPage.qml",
                                          displays: "DisplaysPage.qml", input: "InputPage.qml", workspaces: "WorkspacesPage.qml", nightlight: "NightLightPage.qml",
                                          alerts: "AlertsPage.qml", profiles: "ProfilesPage.qml", system: "SystemPage.qml",
                                          processes: "ProcessesPage.qml", vibe: "VibePage.qml", docker: "DockerPage.qml", wipe: "WipeFilesPage.qml", "omega-agent": "OmoAgentPage.qml",
                                          vms: "VirtualMachinesPage.qml" })
    // Pages that show the live sensors, and pages that show the laptop's settings: only these ask for them.
    readonly property var sensorPages: ["stability", "power", "fans", "gpu", "battery"]
    readonly property var settingPages: ["power", "gpu", "battery", "input", "profiles"]   // input: its keyboard backlight; profiles: the names of what they set
    // what the Docker page remembers while the window is open
    property var dockerPrefs: ({ view: "apps", collapsed: ({}) })
    property string wipeSide: "wipe"   // the side of the Wipe & recover page that is open: "wipe" or "recover"
    property string anchor
    property int anchorTries: 0

    // `anchor`: the part of the page to scroll to (a setting or a fan), looked for until the page has its data.
    function go(name, anchorName) {
        page = name
        body.forceActiveFocus()
        if (anchorName) { anchor = anchorName; anchorTries = 0; anchorTimer.restart() } else anchorTimer.stop()
    }
    function toast(text, kind) { toasts.show(text, kind) }
    function openSearch() { search.open() }

    width: 1280
    height: 860
    minimumWidth: 640
    minimumHeight: 480
    visible: true
    title: "CoolPilot"
    color: theme.background

    Binding { target: dash; property: "pageShown"; value: window.page === "dashboard" }
    SettingsStore { id: store; active: window.settingPages.indexOf(window.page) >= 0 }
    Poller { id: sensors; path: "/sensors"; interval: 2000; active: window.sensorPages.indexOf(window.page) >= 0 }
    Timer {
        id: anchorTimer
        interval: 150; repeat: true
        onTriggered: {
            const loader = pagesRepeater.itemAt(window.pageList.findIndex(p => p.id === window.page))
            const item = loader ? loader.item : null
            if ((item && item.revealNamed && item.revealNamed(window.anchor)) || ++window.anchorTries > 25) stop()
        }
    }
    Connections { target: dash; function onNotify(text, kind) { toasts.show(text, kind) } }

    Shortcut { sequence: "Ctrl+Q"; onActivated: window.close() }
    Shortcut { sequence: "Ctrl+W"; onActivated: window.close() }
    Shortcut { sequence: "Ctrl+K"; onActivated: window.openSearch() }

    Item {
        id: body
        anchors.fill: parent
        focus: true
        // "/" opens the search too, unless it is being typed into something (those keep it).
        Keys.onPressed: (event) => { if (event.text === "/" && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier))) { window.openSearch(); event.accepted = true } }
        LayoutMirroring.enabled: window.mirrored
        LayoutMirroring.childrenInherit: true

        SideBar { id: side; anchors { left: parent.left; top: parent.top; bottom: parent.bottom } }
        Item {
            id: pages
            anchors { left: side.right; right: parent.right; top: parent.top; bottom: parent.bottom }
            Repeater {
                id: pagesRepeater
                // Only the open page is loaded.
                model: window.pageList
                delegate: Loader {
                    id: loader
                    required property var modelData
                    readonly property bool shown: window.page === modelData.id
                    anchors.fill: parent
                    visible: shown
                    enabled: shown
                    active: false
                    source: window.pageFiles[modelData.id]
                    // Only the open page is kept: a page is cheap to build again, and the rest would stay in memory.
                    onShownChanged: { active = shown; if (!shown) Qt.callLater(gc) }
                    Component.onCompleted: if (shown) active = true
                }
            }
        }
    }

    Toasts { id: toasts }

    // Closing the window while a wipe, a recovery or the making of a virtual machine runs asks first: stopped at the next safe place, none leaves anything half done
    property bool closeWhenIdle: false
    property string closing      // what runs: "wipe", "recover" or "vm"
    function working() { return client.wipeRunning() ? "wipe" : client.recoverRunning() ? "recover" : client.vmRunning() ? "vm" : "" }
    onClosing: close => {
        if (!closeWhenIdle && working() !== "") {
            close.accepted = false
            closing = working()
            closeSheet.open()
        }
    }
    Confirm {
        id: closeSheet
        title: window.closing === "wipe" ? "A wipe is running" : window.closing === "vm" ? "A virtual machine is being set up" : "A recovery is running"
        okText: "Stop it and close"; danger: true
        body: window.closing === "vm" ? "Closing now stops it and removes the unfinished machine. A download goes on from here next time."
            : window.closing === "wipe" ? "Closing now stops the wipe at the next safe place and deletes its temporary files. What it has not reached stays as it was."
                                 : "Closing now stops it and closes the drive. Files that were restored already stay, a copy of a drive can go on later, and a scan has to start again."
        onAccepted: {
            if (client.wipeRunning()) client.call(window, "POST", "/wipe-files/stop", {}, () => {})
            if (client.recoverRunning()) client.call(window, "POST", "/recover/stop", {}, () => {})
            if (client.vmRunning()) client.call(window, "POST", "/vms/stop", {}, () => {})
            window.closeWhenIdle = true
            closeWatch.start()
        }
    }
    Timer {
        id: closeWatch
        interval: 300; repeat: true
        onTriggered: if (window.working() === "") { stop(); window.close() }
    }
    SearchPalette { id: search }
}
