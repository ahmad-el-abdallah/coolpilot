import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "Format.js" as Fmt

// Same content as the web page's Dashboard (frontend/src/features/dashboard/DashboardPage.tsx).
ScrollPage {
    id: page
    readonly property var s: dash.sensors
    readonly property var cpu: s.cpu || ({})
    readonly property var gpu: s.gpu || ({})
    readonly property var battery: s.battery || ({})
    readonly property var ram: s.ram || ({})
    readonly property var ssd: s.ssd || ({})
    readonly property var fans: s.fans || []
    readonly property bool loaded: s.cpu !== undefined
    readonly property bool hasRam: ram.used_gb !== undefined && ram.used_gb !== null && ram.total_gb > 0
    readonly property var modes: ["Stability", "Quiet", "Balanced", "Performance", "Gaming"]

    function load(v) { return v && v[0] !== undefined && v[0] !== null ? Number(v[0]).toFixed(2) : "—" }

    ColumnLayout {
        width: parent.width
        spacing: 14

        // The service isn't there: say so, and keep trying.
        ColumnLayout {
            visible: !dash.online && !page.loaded
            Layout.fillWidth: true
            Layout.topMargin: 80
            spacing: 10
            Heading { text: "CoolPilot isn't running"; font.pixelSize: 22; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
            Words { text: "This window connects by itself as soon as the service is back."; color: theme.dim; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
            Words { text: "sudo systemctl restart coolpilot"; font.family: monoFont; color: theme.foreground; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
            Words { text: "or, on OpenRC:  sudo rc-service coolpilot restart"; font.family: monoFont; color: theme.foreground; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
        }

        ColumnLayout {
            visible: dash.online || page.loaded
            Layout.fillWidth: true
            spacing: 14

            Banner {
                visible: !dash.online
                tone: "bad"
                Words { text: "Backend unreachable: " + dash.error; color: theme.foreground; width: Math.min(implicitWidth, parent.width) }
            }
            Banner {
                visible: dash.crash.boot !== undefined
                tone: "bad"
                Glyph { name: "warning"; color: theme.bad; anchors.verticalCenter: undefined }
                Words {
                    text: "The laptop froze or restarted on " + dash.crash.when + " after " + dash.crash.after + "." + (dash.crash.recorded ? " The black box recorded the last 2 minutes." : "")
                    color: theme.foreground; width: Math.min(implicitWidth, parent.width - 340); wrapMode: Text.Wrap
                }
                AppButton { text: "See what happened"; primary: true; onClicked: window.go("history") }
                AppButton { text: "Dismiss"; flat: true; onClicked: dash.dismissCrash() }
            }
            Banner {
                visible: dash.conflicts.length > 0
                Words {
                    width: Math.min(implicitWidth, parent.width); wrapMode: Text.Wrap; color: theme.foreground
                    text: "Another tool is managing the same settings and may undo changes made here:\n"
                          + dash.conflicts.map(c => "  " + c.unit + " — " + c.what).join("\n")
                          + "\nConsider disabling it (sudo systemctl disable --now " + dash.conflicts.map(c => c.unit).join(" ") + ") or only using one tool for these settings."
                }
            }

            Card {
                accented: dash.stability
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 16
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        RowLayout {
                            spacing: 10
                            Heading { text: "Stability mode"; font.pixelSize: 18 }
                            Rectangle {
                                width: tag.implicitWidth + 14; height: 20; radius: 5 * theme.round
                                color: dash.stability ? Qt.rgba(theme.good.r, theme.good.g, theme.good.b, .16) : theme.button
                                Words { id: tag; anchors.centerIn: parent; text: dash.stability ? "ON" : "OFF"; font.pixelSize: 11; font.weight: Font.DemiBold; color: dash.stability ? theme.good : theme.dim }
                            }
                        }
                        Words {
                            text: "Keeps the laptop cool and steady — less heat and current means less stress on the board, which helps laptops that freeze or reset under load."
                            color: theme.dim; wrapMode: Text.Wrap; Layout.fillWidth: true
                        }
                        AppButton { text: "Choose what it changes →"; flat: true; implicitHeight: 24; leftPadding: 0; ink: hovered ? theme.foreground : theme.accent; font.weight: Font.Normal; onClicked: window.go("stability") }
                    }
                    AppButton {
                        text: dash.busy ? "Applying…" : dash.stability ? "Turn off" : "Turn on"
                        primary: !dash.stability
                        implicitHeight: 34
                        enabled: !dash.busy
                        onClicked: dash.toggleStability()
                    }
                }
            }

            GridLayout {
                Layout.fillWidth: true
                columns: page.width > 1400 ? 4 : page.width > 860 ? 3 : page.width > 600 ? 2 : 1
                columnSpacing: 14; rowSpacing: 14

                Card {
                    title: "CPU"; link: "tune →"; onLinked: window.go("power")
                    RowLayout {
                        Layout.fillWidth: true
                        Stat { label: "Temp"; value: Fmt.temp(page.cpu.temp); tone: Fmt.tempTone(page.cpu.temp) }
                        Stat { label: "Clock"; value: Fmt.ghz(page.cpu.mhz); sub: "peak " + Fmt.ghz(page.cpu.mhz_max) }
                        Stat { label: "Usage"; value: Fmt.pct(page.cpu.usage); sub: "load " + page.load(page.cpu.load) }
                    }
                    Sparkline { values: dash.cpuTemp; maxValue: 100; Layout.fillWidth: true; Layout.preferredHeight: 40 }
                }
                Card {
                    title: "GPU"; subtitle: page.gpu.name || "Discrete GPU"; link: "tune →"; onLinked: window.go("gpu")
                    Words { visible: page.gpu.state === "suspended"; text: "Sleeping (saving power) — not polled so it stays asleep."; color: theme.dim; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    ColumnLayout {
                        visible: page.gpu.state !== "suspended"
                        Layout.fillWidth: true
                        spacing: 12
                        RowLayout {
                            Layout.fillWidth: true
                            Stat { label: "Temp"; value: Fmt.temp(page.gpu.temp); tone: Fmt.tempTone(page.gpu.temp) }
                            Stat { label: "Power"; value: Fmt.watts(page.gpu.watts) }
                            Stat { label: "Usage"; value: Fmt.pct(page.gpu.usage); sub: page.gpu.pstate || "" }
                        }
                        Sparkline { values: dash.gpuWatts; Layout.fillWidth: true; Layout.preferredHeight: 40 }
                    }
                }
                Card {
                    title: "Battery"; link: "tune →"; onLinked: window.go("battery")
                    RowLayout {
                        Layout.fillWidth: true
                        Stat { label: "Charge"; value: Fmt.pct(page.battery.percent); sub: page.battery.ac ? "on charger" : "on battery" }
                        Stat { label: "Draw"; value: Fmt.watts(page.battery.watts); sub: page.battery.volts ? page.battery.volts + " V" : "" }
                        Stat { label: "Health"; value: Fmt.pct(page.battery.health); tone: page.battery.health !== null && page.battery.health !== undefined && page.battery.health < 80 ? "warn" : "" }
                    }
                    Sparkline { values: dash.batteryWatts; Layout.fillWidth: true; Layout.preferredHeight: 40 }
                    AppButton {
                        visible: dash.fullOnce.available === true
                        flat: true
                        Layout.alignment: Qt.AlignLeft
                        text: dash.fullOnce.active ? "Charging to 100% · cancel" : "Charge to 100% once"
                        hint: dash.fullOnce.active ? "Cancel and go back to the normal limit" : "Lift the charge limit for one full charge"
                        onClicked: dash.setFullOnce(!dash.fullOnce.active)
                    }
                }
                Card {
                    title: "Cooling"; link: "fans →"; onLinked: window.go("fans")
                    RowLayout {
                        Layout.fillWidth: true
                        Stat { label: "CPU fan"; value: Fmt.rpm(page.fans[0]) }
                        Stat { label: "GPU fan"; value: Fmt.rpm(page.fans[1]) }
                        Stat { label: "SSD"; value: Fmt.temp(page.ssd.temp); tone: page.ssd.temp > 70 ? "warn" : "" }
                    }
                }
                Card {
                    title: "Memory (RAM)"; link: "processes →"; onLinked: window.go("processes")
                    Words { visible: !page.hasRam; text: "RAM info not available"; color: theme.dim }
                    ColumnLayout {
                        visible: page.hasRam
                        Layout.fillWidth: true
                        spacing: 12
                        RowLayout {
                            Layout.fillWidth: true
                            Stat { label: "Used"; value: page.ram.used_gb + " GB"; sub: "of " + page.ram.total_gb + " GB" }
                            Stat { label: "Usage"; value: Fmt.pct(page.ram.used_gb / page.ram.total_gb * 100) }
                            Stat { label: "Available"; value: (page.ram.total_gb - page.ram.used_gb).toFixed(1) + " GB" }
                        }
                        RowLayout {
                            visible: (page.ram.temps || []).length > 0
                            Layout.fillWidth: true
                            Repeater {
                                model: page.ram.temps || []
                                delegate: Stat { required property var modelData; required property int index; label: "Module " + (index + 1); value: Fmt.temp(modelData); tone: modelData > 70 ? "warn" : modelData > 55 ? "good" : "" }
                            }
                        }
                        Sparkline { values: dash.ramPercent; maxValue: 100; Layout.fillWidth: true; Layout.preferredHeight: 40 }
                    }
                }
            }

            Card {
                title: "Current mode"; subtitle: "Quick switch — same as Fn+F5"
                Flow {
                    Layout.fillWidth: true
                    spacing: 8
                    Repeater {
                        model: page.modes
                        delegate: AppButton {
                            required property string modelData
                            text: modelData
                            primary: modelData === "Stability" ? dash.stability : dash.activeProfile === modelData
                            hint: modelData === "Gaming" ? "Best performance: Turbo, full boost, highest power limits, cooler fan curve" : ""
                            onClicked: dash.applyProfile(modelData)
                        }
                    }
                    Words { text: "Platform profile now: " + (page.s.profile || "—"); color: theme.dim; height: 28 }
                }
            }

            Card {
                objectName: "factory-reset"
                title: "Reset everything to default"
                subtitle: "Put the laptop back exactly how it was on first boot — undo everything this app changed."
                Words { text: "Useful if something feels wrong or before handing the laptop to the service center."; color: theme.dim; wrapMode: Text.Wrap; Layout.fillWidth: true }
                AppButton { text: "Reset everything…"; danger: true; enabled: !dash.busy; onClicked: reset.open() }
            }
        }
    }

    ResetSheet { id: reset }
}
