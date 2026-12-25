import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ApplicationWindow {
    id: window

    property string page: startPage
    readonly property bool mirrored: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool reducedMotion: theme.reducedMotion
    readonly property bool narrow: width < 1060
    readonly property bool keyboardMoved: activeFocusItem !== null && activeFocusItem.focusReason !== undefined
                                          && (activeFocusItem.focusReason === Qt.TabFocusReason || activeFocusItem.focusReason === Qt.BacktabFocusReason)

    // Page ids are part of the web page's addresses (#/fans) and never change.
    readonly property var sections: [
        { name: "Overview", pages: [{ id: "dashboard", label: "Dashboard", glyph: "dashboard" }] },
        { name: "Power & Performance", pages: [{ id: "stability", label: "Stability mode", glyph: "shield" }, { id: "power", label: "Power & CPU", glyph: "bolt" },
                                                { id: "fans", label: "Fans", glyph: "fan" }, { id: "gpu", label: "GPU", glyph: "chip" }] },
        { name: "Devices & Display", pages: [{ id: "battery", label: "Battery & Display", glyph: "battery" }, { id: "displays", label: "Displays", glyph: "display" },
                                             { id: "input", label: "Input & Keyboard", glyph: "keyboard" }, { id: "workspaces", label: "Workspaces", glyph: "workspaces" },
                                             { id: "nightlight", label: "Night Light", glyph: "moon" }] },
        { name: "Containers", pages: [{ id: "docker", label: "Docker", glyph: "cube" }] },
        { name: "Development", pages: [{ id: "vibe", label: "Set up Vibe", glyph: "code" }] },
        { name: "Local AI", pages: [{ id: "omega-agent", label: "Omo Agent", glyph: "sparkle" }] },
        { name: "System Resources", pages: [{ id: "processes", label: "Processes", glyph: "tool" }] },
        { name: "Privacy & Storage", pages: [{ id: "wipe", label: "Wipe files", glyph: "trash" }] },
        { name: "Profiles & Automation", pages: [{ id: "profiles", label: "Profiles & backup", glyph: "menu" }, { id: "alerts", label: "Alerts", glyph: "bell" }] },
        { name: "Diagnostics", pages: [{ id: "history", label: "History & black box", glyph: "history" }, { id: "report", label: "Repair report", glyph: "file" },
                                      { id: "diagnostics", label: "Crash diagnostics", glyph: "warning" }] },
        { name: "System", pages: [{ id: "system", label: "System & warranty", glyph: "settings" }] }
    ]
    readonly property var pageList: sections.reduce((all, s) => all.concat(s.pages), [])

    function go(name) { page = name; body.forceActiveFocus() }

    width: 1280
    height: 860
    minimumWidth: 640
    minimumHeight: 480
    visible: true
    title: "CoolPilot"
    color: theme.background

    Binding { target: dash; property: "pageShown"; value: window.page === "dashboard" }
    Connections { target: dash; function onNotify(text, kind) { toasts.show(text, kind) } }

    Shortcut { sequence: "Ctrl+Q"; onActivated: window.close() }
    Shortcut { sequence: "Ctrl+W"; onActivated: window.close() }

    Item {
        id: body
        anchors.fill: parent
        focus: true
        LayoutMirroring.enabled: window.mirrored
        LayoutMirroring.childrenInherit: true

        SideBar { id: side; anchors { left: parent.left; top: parent.top; bottom: parent.bottom } }
        Item {
            id: pages
            anchors { left: side.right; right: parent.right; top: parent.top; bottom: parent.bottom }
            Repeater {
                // A page stays once it was opened, so it keeps its place.
                model: window.pageList
                delegate: Loader {
                    id: loader
                    required property var modelData
                    readonly property bool shown: window.page === modelData.id
                    anchors.fill: parent
                    visible: shown
                    enabled: shown
                    active: false
                    source: modelData.id === "dashboard" ? "DashboardPage.qml" : "PlaceholderPage.qml"
                    onShownChanged: if (shown) active = true
                    Component.onCompleted: if (shown) active = true
                    onLoaded: if (modelData.id !== "dashboard") { item.pageId = modelData.id; item.title = modelData.label }
                }
            }
        }
    }

    Toasts { id: toasts }
}
