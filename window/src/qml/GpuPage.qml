import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Format.js" as Fmt

// GPU readings, its power limits, and which GPU draws the desktop (frontend/src/features/power/GpuPage.tsx).
ScrollPage {
    id: page
    readonly property var g: (sensors.data || {}).gpu || ({})
    readonly property bool shown: window.page === "gpu"
    readonly property var dm: desktop.data
    property bool busy: false
    readonly property string igpuName: dm && dm.igpu ? dm.igpu.name : "Integrated GPU"
    readonly property string dgpuName: dm && dm.dgpu ? dm.dgpu.name : "NVIDIA dGPU"
    readonly property var modeLabels: ({ dgpu: dgpuName + " (Direct)", igpu: igpuName + " (Save VRAM)" })
    function nameOf(mode) { return mode === "igpu" ? igpuName : dgpuName }

    Poller { id: desktop; path: "/gpu/desktop-mode"; interval: 10000; active: page.shown }

    function choose(mode) {
        if (busy || mode === dm.configured) return
        busy = true
        client.call(page, "POST", "/gpu/desktop-mode", { mode: mode }, (next, error) => {
            busy = false
            if (error !== "") { window.toast(error, "bad"); desktop.refresh(); return }
            desktop.put(next)
            window.toast(next.restart_required ? "Saved " + modeLabels[mode] + " — log out and back in to apply" : "Desktop GPU set to " + modeLabels[mode], "good")
        })
    }
    function restartSession() {
        restart.close()
        busy = true
        client.call(page, "POST", "/gpu/desktop-mode/restart", {}, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); busy = false; return }
            window.toast("Restarting Hyprland session…", "good")
        })
    }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Card {
            title: page.g.name || "NVIDIA GPU"
            subtitle: page.g.driver ? "Driver " + page.g.driver + " · " + page.g.state : (page.g.state || "")
            RowLayout {
                visible: page.g.state === "suspended"
                spacing: 8
                Glyph { name: "moon"; color: theme.dim }
                Words { text: "The GPU is asleep. It wakes automatically when a game or app needs it."; color: theme.dim; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone }
            }
            GridLayout {
                visible: page.g.state !== "suspended"
                Layout.fillWidth: true
                columns: page.width > 760 ? 5 : page.width > 520 ? 3 : 2
                columnSpacing: 14; rowSpacing: 10
                Stat { label: "Temp"; value: Fmt.temp(page.g.temp); tone: Fmt.tempTone(page.g.temp) }
                Stat { label: "Power"; value: Fmt.watts(page.g.watts) }
                Stat { label: "Clock"; value: page.g.mhz !== null && page.g.mhz !== undefined ? page.g.mhz + " MHz" : "—" }
                Stat { label: "Usage"; value: Fmt.pct(page.g.usage) }
                Stat { label: "VRAM"; value: page.g.vram_used !== null && page.g.vram_used !== undefined ? Math.round(page.g.vram_used) + " / " + Math.round(page.g.vram_total || 0) + " MB" : "—" }
            }
        }
        Card {
            title: "GPU power & heat"
            SettingControl { key: "gpu_dynamic_boost" }
            SettingControl { key: "gpu_temp_target" }
        }
        Card {
            visible: !page.dm || !page.dm.available
            title: "Desktop GPU"
            Words {
                text: page.dm ? "Desktop GPU switching requires both an integrated GPU and an NVIDIA GPU in an active desktop session." : "Checking GPUs…"
                color: theme.dim; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone
            }
        }
        Card {
            visible: page.dm !== undefined && page.dm !== null && page.dm.available === true
            title: "Desktop GPU"
            subtitle: "Choose which GPU renders Hyprland and desktop apps. Takes effect on your next login."
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Badge { visible: !!page.dm && !!page.dm.restart_required; text: "restart session to apply"; tone: "warn" }
                Badge {
                    visible: !!page.dm && !!page.dm.active
                    text: "Running now: " + (page.dm ? page.nameOf(page.dm.active) : "")
                    tone: page.dm && page.dm.active === page.dm.configured ? "good" : "warn"
                }
                Badge { text: "Saved: " + (page.dm ? page.nameOf(page.dm.configured) : ""); tone: "info" }
                Badge { visible: !!page.dm && !!page.dm.display_owner; text: "Screen wired to: " + (page.dm ? page.nameOf(page.dm.display_owner) : ""); tone: "info" }
            }
            SettingRow {
                label: "Hyprland & desktop rendering"
                help: "Switch to " + page.igpuName + " to keep RTX VRAM free for Omo Agent and CUDA, or keep " + page.dgpuName + " for direct gaming output."
                Segmented {
                    options: ["dgpu", "igpu"]
                    labels: page.modeLabels
                    current: page.dm ? page.dm.configured : undefined
                    locked: page.busy
                    onPicked: (m) => page.choose(m)
                }
            }
            Repeater {
                model: [{ mode: "dgpu", pros: "Best gaming latency/VRR, keeps full system RAM free", cons: "Desktop apps use ~400–540 MB of RTX VRAM" },
                        { mode: "igpu", pros: "Frees ~400–540 MB of RTX VRAM for Omo Agent / CUDA, smoother UI during inference", cons: "Uses ~300–500 MB system RAM; launch games with prime-run" }]
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 2
                    Words { text: page.modeLabels[modelData.mode]; color: theme.foreground; font.weight: page.dm && page.dm.configured === modelData.mode ? Font.DemiBold : Font.Normal }
                    Words { text: "+ " + modelData.pros; color: theme.good; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone }
                    Words { text: "– " + modelData.cons; color: theme.warning; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone }
                }
            }
            Banner {
                tone: "warn"
                visible: !!page.dm && page.dm.configured === "igpu" && page.dm.display_owner === "dgpu"
                Words {
                    width: Math.min(implicitWidth, parent.width); wrapMode: Text.Wrap; color: theme.foreground
                    text: "Your laptop panel is currently wired to the NVIDIA GPU in BIOS (Direct MUX). Switching to " + page.igpuName
                          + " still moves desktop app rendering off the RTX VRAM, but switch BIOS graphics to Hybrid mode if you also want the NVIDIA GPU to sleep at 0 W."
                }
            }
            Banner {
                visible: !!page.dm && page.dm.restart_required === true
                Words {
                    width: Math.min(implicitWidth, parent.width - 200); wrapMode: Text.Wrap; color: theme.foreground
                    text: page.dm ? "Log out and back in (or restart Hyprland) to switch from " + page.nameOf(page.dm.active) + " to " + page.nameOf(page.dm.configured) + "." : ""
                }
                AppButton { text: "Restart Hyprland now"; primary: true; enabled: !page.busy; onClicked: restart.open() }
            }
        }
    }

    Sheet {
        id: restart
        title: "Restart Hyprland session?"
        sheetWidth: 520
        Words {
            Layout.fillWidth: true; wrapMode: Text.Wrap; color: theme.foreground; elide: Text.ElideNone
            text: "This closes all open windows and restarts your Hyprland session so " + (page.dm ? page.nameOf(page.dm.configured) : "") + " becomes active. Save any unsaved work first."
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            AppButton { text: "Cancel"; flat: true; onClicked: restart.close() }
            AppButton { text: "Restart session"; danger: true; onClicked: page.restartSession() }
        }
    }
}
