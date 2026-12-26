import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Format.js" as Fmt
import "Stability.js" as Stab

// What Stability mode does, item by item (frontend/src/features/power/StabilityPage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "stability"
    readonly property var st: poll.data
    readonly property var s: sensors.data || ({})
    readonly property var cpu: s.cpu || ({})
    readonly property var gpu: s.gpu || ({})
    readonly property var battery: s.battery || ({})
    property bool busy: false
    readonly property var labels: {
        const m = {}
        for (const k in Stab.INFO) m[k] = Stab.INFO[k].title
        return m
    }
    readonly property bool differs: !!st && st.on && (st.items.some(i => i.status === "different") || st.fans.status === "different")

    Poller { id: poll; path: "/stability"; interval: 5000; active: page.shown }

    // Asks the service and shows what it says. `only`: the settings this is about, so notes about the others stay out.
    function run(path, body, message, only, after) {
        busy = true
        client.call(page, "POST", path, body, (r, error) => {
            busy = false
            if (error !== "") { window.toast(error, "bad"); poll.refresh(); if (after) after(false); return }
            if (r.state !== undefined) {
                poll.put(r.state)
                const sum = Fmt.summarize(r.results, only, labels)
                if (sum.failed.length) window.toast("Some settings failed: " + sum.failed.join("; "), "bad")
                else window.toast(sum.notes.length ? message + " (" + sum.notes.join("; ") + ")" : message, "good")
            } else {
                poll.put(r)
                window.toast(message, "good")
            }
            store.refresh()
            if (after) after(true)
        })
    }
    function patch(key, change, after) {
        const items = {}
        items[key] = change
        run("/stability/config", { items: items }, st.on ? "Saved and applied" : "Saved — applies when Stability mode is on", [key], after)
    }
    function pickSection(id, title, mode) {
        const sec = st.sections.filter(x => x.id === id)[0]
        run("/stability/section", { section: id, mode: mode },
            mode === "default" ? title + ": factory settings restored" : title + ": " + (st.on ? "Stability settings applied" : "part of Stability mode"),
            sec ? sec.keys : [])
    }
    function summary(items, pick) {
        return items.map(i => Stab.INFO[i.key].short + " " + Stab.formatValue(i, pick(i))).join(" · ")
    }

    ColumnLayout {
        width: parent.width
        spacing: 14

        Words { visible: !page.st; text: poll.error !== "" ? poll.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.st
            accented: !!page.st && page.st.on
            RowLayout {
                Layout.fillWidth: true
                spacing: 16
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Flow {
                        Layout.fillWidth: true
                        spacing: 10
                        Glyph { name: "shield"; color: theme.accent; size: 20 }
                        Heading { text: "Stability mode"; font.pixelSize: 18 }
                        Badge { text: page.st && page.st.on ? "ON" : "OFF"; tone: page.st && page.st.on ? "good" : "" }
                        Badge { text: page.st ? page.st.power_source : ""; tone: "info" }
                    }
                    Words {
                        text: "Less heat and less current means less flexing of the board and its solder joints — it helps laptops that freeze or reset under load. Choose below exactly which protections you want."
                        color: theme.dim; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone
                    }
                    Rectangle {
                        Layout.fillWidth: true; Layout.preferredHeight: 6; radius: 3 * theme.round; color: theme.button
                        Rectangle {
                            height: parent.height; radius: parent.radius; color: theme.accent
                            width: page.st && page.st.total_count ? parent.width * page.st.enabled_count / page.st.total_count : 0
                        }
                    }
                    Words { text: page.st ? page.st.enabled_count + " of " + page.st.total_count + " protections included" : ""; color: theme.dim; font.pixelSize: 12 }
                }
                ColumnLayout {
                    Layout.alignment: Qt.AlignTop
                    spacing: 10
                    AppButton {
                        Layout.alignment: Qt.AlignRight
                        implicitHeight: 34
                        text: page.busy ? "Applying…" : page.st && page.st.on ? "Turn off" : "Turn on"
                        primary: !!page.st && !page.st.on
                        enabled: !page.busy
                        onClicked: page.run("/stability", { enabled: !page.st.on }, page.st.on ? "Stability mode off — previous values restored" : "Stability mode on")
                    }
                    RowLayout {
                        spacing: 8
                        Toggle {
                            on: !!page.st && page.st.boot
                            enabled: !page.busy
                            text: "Turn on at every boot"
                            onClicked: page.run("/stability/boot", { enabled: !on }, on ? "Not applied at boot" : "Stability mode will turn on at every boot")
                        }
                        Words { text: "Turn on at every boot"; color: theme.body; font.pixelSize: 13 }
                    }
                }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: page.width > 700 ? 4 : 2
                columnSpacing: 14; rowSpacing: 10
                Stat { label: "CPU"; value: Fmt.temp(page.cpu.temp); tone: Fmt.tempTone(page.cpu.temp); sub: Fmt.ghz(page.cpu.mhz) + " avg" }
                Stat { label: "GPU"; value: page.gpu.state === "suspended" ? "asleep" : Fmt.temp(page.gpu.temp); tone: Fmt.tempTone(page.gpu.temp) }
                Stat { label: "Battery draw"; value: Fmt.watts(page.battery.watts); sub: page.battery.ac ? "on charger" : "on battery" }
                Stat { label: "Fans"; value: (page.s.fans || []).map(f => f === null || f === undefined ? "—" : f).join(" / ") || "—"; sub: "rpm" }
            }
            Banner {
                visible: page.differs
                Words { text: "Some values were changed since Stability mode was applied."; color: theme.foreground; height: 28 }
                AppButton { text: "Re-apply"; enabled: !page.busy; onClicked: page.run("/stability", { enabled: true }, "Re-applied") }
            }
        }

        Card {
            visible: !!page.st
            title: "Quick setups"; subtitle: "Start from a preset, then fine-tune any item below."
            GridLayout {
                Layout.fillWidth: true
                columns: page.width > 900 ? 3 : 1
                columnSpacing: 12; rowSpacing: 12
                Repeater {
                    model: Stab.PRESETS
                    delegate: ModeTile {
                        required property var modelData
                        heading: modelData.title; body: modelData.text
                        enabled: !page.busy
                        onClicked: {
                            if (modelData.items) page.run("/stability/config", { items: modelData.items, fans: modelData.fans }, modelData.title + " setup " + (page.st.on ? "applied" : "saved"))
                            else page.run("/stability/reset", {}, modelData.title + " setup " + (page.st.on ? "applied" : "saved"))
                        }
                    }
                }
            }
        }

        Repeater {
            model: page.st ? page.st.sections.length : 0   // a count: every poll gives new data, and a new list would rebuild every row
            delegate: Card {
                id: section
                required property int index
                readonly property var sec: page.st.sections[index]
                readonly property var items: page.st.items.filter(i => sec.keys.indexOf(i.key) >= 0)
                readonly property var avail: items.filter(i => i.setting.available)
                readonly property string heading: Stab.SECTION_TITLES[sec.id] || sec.id
                visible: avail.length > 0
                title: heading
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    ModeTile {
                        heading: "Default"; glyph: "settings"; active: section.sec.mode === "default"; activeLabel: "selected"; enabled: !page.busy
                        body: "Factory settings, like the first boot"
                        values: page.summary(section.avail, i => i.setting.default)
                        onClicked: if (!active) page.pickSection(section.sec.id, section.heading, "default")
                    }
                    ModeTile {
                        heading: "Stability"; glyph: "shield"; active: section.sec.mode === "stability"; activeLabel: "selected"; enabled: !page.busy
                        body: page.st.on ? "Protective settings, active now" : "Protective settings, applied when Stability mode is on"
                        values: page.summary(section.avail, i => i.value)
                        onClicked: if (!active) page.pickSection(section.sec.id, section.heading, "stability")
                    }
                }
                Words { visible: section.sec.mode === "mixed"; text: "Mixed — some items below are in Stability mode and some aren't."; color: theme.dim; font.pixelSize: 12 }
                Repeater {
                    model: section.items.length
                    delegate: StabilityRow {
                        required property int index
                        readonly property var entry: section.items[index]
                        item: entry
                        on: page.st.on
                        busy: page.busy
                        onPatch: (change, done) => page.patch(entry.key, change, done)
                        onReset: page.run("/stability/reset", { key: entry.key }, Stab.INFO[entry.key].title + " reset", [entry.key])
                    }
                }
            }
        }

        Card {
            visible: !!page.st && page.st.fans.available === true
            title: "Fans"
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ModeTile {
                    heading: "Default"; glyph: "settings"; active: !!page.st && !page.st.fans.enabled; activeLabel: "selected"; enabled: !page.busy
                    body: "Factory automatic curves (also sets the Fans page to Default)"
                    onClicked: if (!active) page.pickSection("fans", "Fans", "default")
                }
                ModeTile {
                    heading: "Stability"; glyph: "shield"; active: !!page.st && page.st.fans.enabled; activeLabel: "selected"; enabled: !page.busy
                    body: page.st ? page.st.fans.preset + " curve — fans start early and " + (page.st.fans.preset === "stability" ? "never fully stop" : "follow this preset") : ""
                    onClicked: if (!active) page.pickSection("fans", "Fans", "stability")
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 10
                opacity: page.st && page.st.fans.enabled ? 1 : .55
                Flow {
                    Layout.fillWidth: true
                    spacing: 8
                    Words { text: "Stability curve:"; color: theme.dim; height: 28 }
                    Segmented {
                        options: page.st ? Object.keys(page.st.fans.presets) : []
                        current: page.st ? page.st.fans.preset : undefined
                        locked: page.busy || !page.st || !page.st.fans.enabled
                        onPicked: (v) => page.run("/stability/config", { fans: { preset: v } }, "Fan curve: " + v, [])
                    }
                    AppButton {
                        visible: !!page.st && page.st.fans.preset !== page.st.fans.recommended.preset
                        text: "reset"; flat: true; ink: theme.accent
                        onClicked: page.run("/stability/reset", { key: "fans" }, "Fan option reset", [])
                    }
                }
                FanCurve {
                    Layout.fillWidth: true
                    editable: false
                    points: page.st ? page.st.fans.presets[page.st.fans.preset] || [] : []
                    currentTemp: page.cpu.temp
                }
                Words {
                    text: "+ Cooler, steadier chips under load.   – Louder.   Fine-tune curves on the Fans page (Stability mode's curve wins while it's on)."
                    color: theme.dim; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone
                }
            }
        }

        Card {
            visible: !!page.st
            title: "Good to know"
            Repeater {
                model: ["Stability mode is a workaround, not a fix — moving or pressing the laptop can still freeze it.",
                        "Changes on this page apply immediately while it's on. Switching a single item off restores that item's value from before Stability mode.",
                        "Default on a section puts that section's factory (first-boot) values back right away and leaves it out of Stability mode. Stability puts it back in.",
                        "It re-applies automatically after sleep and when you plug in or unplug the charger (the firmware changes its limits then).",
                        "Need full power for a game or a big job? Turn it off, keep the laptop still on a desk, and turn it back on afterwards."]
                delegate: Words { required property string modelData; text: "•  " + modelData; color: theme.body; wrapMode: Text.Wrap; Layout.fillWidth: true; elide: Text.ElideNone; font.pixelSize: 13 }
            }
            AppButton { text: "Reset everything to recommended"; enabled: !page.busy; onClicked: page.run("/stability/reset", {}, "Everything reset to recommended") }
        }
    }
}
