import QtQuick
import QtQuick.Layouts
import CoolPilot

// The biggest users of memory, and a button that drops the file caches (frontend/src/features/processes/ProcessesPage.tsx).
ScrollPage {
    id: page
    readonly property bool shown: window.page === "processes"
    readonly property var info: procs.data
    property string filter: ""
    property string sortKey: "rss_kb"
    property bool sortDesc: true
    property bool cleaning: false
    property bool compact: false
    readonly property var heads: [["pid", "PID"], ["name", "Name"], ["rss_gb", "RSS (GB)"], ["pct_mem", "%MEM"], ["", "Command"]]
    readonly property var widths: [1, 2, 1, 1, 5]

    Poller { id: procs; path: "/processes"; interval: 5000; active: page.shown }

    // The rows to show: filtered, then sorted. Pure, so the test can run it.
    function visibleRows(list, text, key, desc) {
        const f = text.toLowerCase()
        const rows = (list || []).filter(p => f === "" || p.name.toLowerCase().indexOf(f) >= 0 || p.cmdline.toLowerCase().indexOf(f) >= 0 || String(p.pid).indexOf(f) >= 0)
        rows.sort((a, b) => {
            const av = a[key], bv = b[key]
            if (av === bv) return 0
            return (av > bv ? 1 : -1) * (desc ? -1 : 1)
        })
        return rows
    }
    readonly property var shownRows: visibleRows(info ? info.processes : [], filter, sortKey, sortDesc)

    function sortBy(key) {
        if (key === "") return
        sortDesc = sortKey === key ? !sortDesc : true
        sortKey = key
    }
    function clean() {
        cleaning = true
        client.call(page, "POST", "/processes/clean", { compact: compact }, (r, error) => {
            cleaning = false
            if (error !== "") { window.toast(error, "bad"); return }
            window.toast("Freed " + r.freed_gb.toFixed(2) + " GB of cached memory", "good")
            procs.refresh()
        })
    }

    ColumnLayout {
        width: parent.width
        spacing: 14
        Words { visible: !page.info; text: procs.error !== "" ? procs.error : "Loading…"; color: theme.dim; Layout.fillWidth: true }

        Card {
            visible: !!page.info
            title: "Memory processes"
            subtitle: "Top processes by RAM usage (RSS)"
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Field {
                    id: filterField
                    objectName: "process-filter"
                    Layout.maximumWidth: 400
                    placeholderText: "Filter by name, PID, or command…"
                    onTextEdited: page.filter = text
                }
                Item { Layout.fillWidth: true }
                AppButton { objectName: "clean-ram"; text: page.cleaning ? "Cleaning…" : "Clean RAM (drop caches)"; primary: true; busy: page.cleaning; enabled: !page.cleaning; onClicked: cleanSheet.open() }
            }
            GridLayout {
                Layout.fillWidth: true
                columns: page.heads.length
                columnSpacing: 12; rowSpacing: 0
                Repeater {
                    model: page.heads.length
                    delegate: Item {
                        id: head
                        required property int index
                        readonly property string key: page.heads[index][0]
                        objectName: "sort-" + key
                        Layout.fillWidth: true
                        Layout.preferredWidth: page.widths[index] * 100
                        Layout.minimumWidth: 0
                        implicitHeight: 24
                        Accessible.role: Accessible.Button
                        Accessible.name: page.heads[index][1]
                        signal clicked()
                        onClicked: page.sortBy(key)
                        Words {
                            anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter }
                            font.pixelSize: 12; font.weight: Font.DemiBold
                            color: page.sortKey === head.key || head.key === "" ? theme.foreground : theme.dim
                            text: page.heads[head.index][1] + (page.sortKey === head.key ? (page.sortDesc ? "  ▼" : "  ▲") : "")
                        }
                        MouseArea { anchors.fill: parent; enabled: head.key !== ""; cursorShape: Qt.PointingHandCursor; onClicked: head.clicked() }
                    }
                }
            }
            Table {
                columns: ["", "", "", "", ""]
                widths: page.widths
                rows: page.shownRows.map(p => [{ text: String(p.pid), mono: true }, p.name, { text: p.rss_gb.toFixed(2), mono: true },
                                               { text: p.pct_mem.toFixed(1) + "%", mono: true }, { text: p.cmdline, mono: true, elide: true }])
            }
            Words { visible: page.shownRows.length === 0; text: "No processes found"; color: theme.dim; Layout.alignment: Qt.AlignHCenter }
        }

        Card {
            visible: !!page.info && page.info.swap.total_kb > 0
            title: "Swap"
            RowLayout {
                Layout.fillWidth: true
                spacing: 24
                Stat { label: "Used"; value: page.info ? page.info.swap.used_gb + " / " + page.info.swap.total_gb + " GB" : "" }
                Stat { label: "Usage"; value: page.info ? page.info.swap.pct_used + "%" : "" }
                Stat { label: "Free"; value: page.info ? page.info.swap.free_gb + " GB" : "" }
            }
        }
    }

    Confirm {
        id: cleanSheet
        title: "Clean RAM?"
        okText: "Clean now"
        onAccepted: page.clean()
        Words { text: "This writes 3 to /proc/sys/vm/drop_caches, which frees the page cache (cached file data), the dentry cache (directory entries) and the inode cache."; color: theme.body; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
        Words { text: "Safe: it does not kill processes or swap out anonymous memory. There may be a brief burst of disk reads while files are read back in."; color: theme.body; wrapMode: Text.Wrap; elide: Text.ElideNone; Layout.fillWidth: true }
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Toggle { objectName: "compact"; on: page.compact; text: "Also compact memory"; onClicked: page.compact = !page.compact }
            Words { Layout.fillWidth: true; text: "Also compact memory (compact_memory) — may stall the system briefly; useful for fragmentation."; color: theme.body; wrapMode: Text.Wrap; elide: Text.ElideNone }
        }
    }
}
