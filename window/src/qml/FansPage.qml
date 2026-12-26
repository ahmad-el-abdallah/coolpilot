import QtQuick
import QtQuick.Layouts
import CoolPilot
import "Format.js" as Fmt

// Fan mode and a curve for each fan (frontend/src/features/power/FansPage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "fans"
    readonly property var d: fans.data
    readonly property var s: sensors.data || ({})
    readonly property var cpu: s.cpu || ({})
    readonly property var gpu: s.gpu || ({})
    property var draft: ({})     // fan number -> points not applied yet
    property bool busy: false
    readonly property string mode: d && d.mode ? d.mode : "default"

    Poller { id: fans; path: "/fans"; interval: 10000; active: page.shown }

    function dropDraft(fan) { const n = Object.assign({}, draft); delete n[fan]; draft = n }
    function send(fan, body, message) {
        client.call(page, "POST", "/fans/" + fan, body, (r, error) => {
            if (error !== "") { window.toast(error, "bad"); fans.refresh(); return }
            fans.put(r)
            dropDraft(fan)
            window.toast(message, "good")
        })
    }
    function setMode(m) {
        busy = true
        client.call(page, "POST", "/fans/mode", { mode: m }, (r, error) => {
            busy = false
            if (error !== "") { window.toast(error, "bad"); fans.refresh(); return }
            fans.put(r)
            draft = ({})
            const failed = Fmt.summarize(r.results).failed
            if (failed.length) window.toast("Couldn't set the fans: " + failed.join("; "), "bad")
            else if (m === "default") window.toast("Fans back to factory default", "good")
            else window.toast((m === "stability" ? "Stability" : "Performance") + " fan curve on — kept after reboot and mode changes", "good")
        })
    }
    function tempOf(fan) { return fan === 1 ? cpu.temp : (gpu.temp !== null && gpu.temp !== undefined ? gpu.temp : cpu.temp) }

    ColumnLayout {
        width: parent.width
        spacing: 14

        ColumnLayout {
            visible: !page.d
            Layout.fillWidth: true
            Words { text: fans.error !== "" ? fans.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }
        }
        Card {
            visible: !!page.d && !page.d.available
            title: "Fans"
            Words { text: "Custom fan curves are not supported."; color: theme.foreground }
        }
        Card {
            visible: !!page.d && page.d.available === true
            title: "Fan mode"; subtitle: "Your choice is kept after reboot, sleep and Silent / Balanced / Turbo changes."
            Banner {
                visible: !!page.d && page.d.controlled_by === "stability_mode"
                Words {
                    width: Math.min(implicitWidth, parent.width - 160); wrapMode: Text.Wrap; color: theme.foreground
                    text: "Stability mode's own fan option is controlling the fans right now. This choice takes over again when Stability mode is off or its fan option is excluded."
                }
                AppButton { text: "Stability page →"; flat: true; onClicked: window.go("stability") }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: page.width > 1180 ? 4 : page.width > 700 ? 2 : 1
                columnSpacing: 12; rowSpacing: 12
                ModeTile {
                    heading: "Default"; glyph: "settings"; active: page.mode === "default"; enabled: !page.busy
                    body: "Factory ASUS behaviour — exactly like the first boot. The firmware picks the curve for Silent / Balanced / Turbo."
                    plus: "Quietest at idle; fans can stop completely."; minus: "Temperatures swing more between idle and load."
                    curve: page.mode === "default" && page.d ? (page.d.fans.filter(f => !f.custom)[0] || ({})).points || null : null
                    onClicked: if (!active) page.setMode("default")
                }
                ModeTile {
                    heading: "Stability"; glyph: "shield"; active: page.mode === "stability"; enabled: !page.busy
                    body: "Made for the freeze problem: fans start early, ramp smoothly and never fully stop."
                    plus: "Cooler and, above all, steadier chips — fewer heat swings stressing weak solder joints."; minus: "A soft fan hum even at idle."
                    curve: page.d ? page.d.stability_curve || null : null
                    onClicked: if (!active) page.setMode("stability")
                }
                ModeTile {
                    heading: "Performance"; glyph: "bolt"; active: page.mode === "performance"; enabled: !page.busy
                    body: "Fans start earlier and run faster than balanced — for sustained loads like local AI / LLMs."
                    plus: "Keeps CPU and GPU cooler under long loads."; minus: "Louder than balanced at idle."
                    curve: page.d && page.d.presets ? page.d.presets.performance || null : null
                    onClicked: if (!active) page.setMode("performance")
                }
                ModeTile {
                    heading: "Custom"; glyph: "tool"; active: page.mode === "custom"; choice: false
                    body: page.mode === "custom" ? "Your own curves from the editors below. They stick like the other modes."
                                                  : "Drag the points in an editor below and press “Apply curve” to make your own."
                }
            }
        }

        Repeater {
            model: page.d && page.d.available ? page.d.fans.length : 0   // a count: a new list every poll would rebuild the cards
            delegate: Card {
                id: fanCard
                required property int index
                readonly property var fanData: page.d.fans[index]
                readonly property int fan: fanData.fan
                readonly property var pts: page.draft[fan] !== undefined ? page.draft[fan] : fanData.points
                objectName: "fan-" + fan
                title: fanData.label
                subtitle: "Now " + Fmt.rpm((page.s.fans || [])[fan - 1]) + " · " + Fmt.temp(page.tempOf(fan))
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Badge { text: fanCard.fanData.custom ? "custom curve" : "firmware auto"; tone: fanCard.fanData.custom ? "info" : "" }
                    Item { Layout.fillWidth: true }
                    Words { text: "Custom"; color: theme.body }
                    Toggle {
                        on: fanCard.fanData.custom
                        text: "Custom curve for " + fanCard.fanData.label
                        onClicked: page.send(fanCard.fan, { custom: !on }, !on ? "Custom curve on" : "Back to firmware curve")
                    }
                }
                FanCurve {
                    Layout.fillWidth: true
                    points: fanCard.pts
                    currentTemp: page.tempOf(fanCard.fan)
                    onEdited: (p) => { const n = Object.assign({}, page.draft); n[fanCard.fan] = p; page.draft = n }
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 8
                    Words { text: "Start from:"; color: theme.dim; height: 28 }
                    Repeater {
                        model: page.d && page.d.presets ? Object.keys(page.d.presets).length : 0
                        delegate: AppButton {
                            required property int index
                            readonly property string presetName: Object.keys(page.d.presets)[index]
                            text: presetName; flat: true
                            onClicked: { const n = Object.assign({}, page.draft); n[fanCard.fan] = page.d.presets[presetName]; page.draft = n }
                        }
                    }
                    AppButton { text: "Reset"; onClicked: page.send(fanCard.fan, { reset: true }, "Fan curve reset to factory") }
                    AppButton {
                        text: "Apply curve"; primary: true
                        enabled: page.draft[fanCard.fan] !== undefined
                        onClicked: page.send(fanCard.fan, { points: fanCard.pts, custom: true }, "Fan curve applied")
                    }
                }
            }
        }
    }
}
