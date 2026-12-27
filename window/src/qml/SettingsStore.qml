import QtQuick
import CoolPilot

// The laptop's settings (/api/settings), kept as App.tsx keeps them: read every 10 s while a page
// that shows them is open, and once more whenever a page or the search asks.
Item {
    id: store
    property bool active: false
    readonly property var list: poll.data || []
    property var byKey: ({})

    Poller { id: poll; path: "/settings"; interval: 10000; active: store.active }
    Connections {
        target: poll
        function onDataChanged() {
            const m = {}
            for (const s of store.list) m[s.key] = s
            store.byKey = m
        }
    }

    function refresh() { poll.refresh() }

    // done(ok) is told whether the laptop took it, so a slider can go back where it was.
    function set(key, value, done) {
        client.call(store, "POST", "/settings/" + key, { value: value }, (updated, error) => {
            if (error !== "") {
                window.toast(error, "bad")
                refresh()
                if (done) done(false)
                return
            }
            poll.put(store.list.map(s => s.key === key ? updated : s))
            window.toast(updated.label + " updated", "good")
            if (key === "platform_profile" || key === "cpu_boost") refresh() // the firmware changes related values
            if (done) done(true)
        })
    }
}
