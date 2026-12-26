.pragma library

// The arithmetic and wording of the Docker page (frontend/src/features/docker/containerApps.ts, containerStatus.ts, formatBytes.ts).

var STATUS_TONE = { running: "good", restarting: "warn", paused: "info", exited: "bad", dead: "bad", created: "info" }
var ACTION_DONE = { start: "started", stop: "stopped", restart: "restarted", pause: "paused", unpause: "resumed", kill: "killed", remove: "removed" }
var STANDALONE = "__standalone__"

// Counts in 1024s, as Docker does (the Wipe page counts in 1000s, as drives are sold).
function formatBytes(n) {
    if (!n) return "0 B"
    var u = ["B", "KB", "MB", "GB", "TB"]
    var i = Math.min(Math.floor(Math.log(n) / Math.log(1024)), u.length - 1)
    return (n / Math.pow(1024, i)).toFixed(i ? 1 : 0) + " " + u[i]
}
function mem(mb) {
    return mb === null || mb === undefined ? "—" : mb >= 1024 ? (mb / 1024).toFixed(1) + " GB" : Math.round(mb) + " MB"
}

function isUp(c) { return c.status === "running" || c.status === "restarting" }
function canStart(c) { return c.status !== "running" && c.status !== "paused" && c.status !== "restarting" }

// One group per Docker Compose project ("app"); containers without one go to "Standalone".
function groupByApp(list) {
    var map = {}, order = []
    list.forEach(function (c) {
        var key = c.project || STANDALONE
        var g = map[key]
        if (!g) { g = { key: key, name: c.project || "Standalone", dir: c.working_dir || "", items: [], running: 0, restarting: 0 }; map[key] = g; order.push(g) }
        g.items.push(c)
        if (c.status === "running") g.running++
        if (c.status === "restarting") g.restarting++
    })
    function label(c) { return c.service || c.name }
    order.forEach(function (g) {
        g.items.sort(function (a, b) { return (Number(b.status === "running") - Number(a.status === "running")) || label(a).localeCompare(label(b)) })
    })
    return order.sort(function (a, b) {
        return (Number(a.key === STANDALONE) - Number(b.key === STANDALONE)) || (Number(b.running > 0) - Number(a.running > 0)) || a.name.localeCompare(b.name)
    })
}

// The containers matching the filter (by name, image, status, app or service).
function filtered(list, text) {
    var f = (text || "").toLowerCase()
    return (list || []).filter(function (c) {
        return !f || [c.name, c.image, c.status, c.project, c.service].some(function (x) { return (x || "").toLowerCase().indexOf(f) >= 0 })
    })
}

// The flat "All" view: filtered by name, image or status, then sorted by one column.
function sortedAll(list, text, key, desc) {
    var f = (text || "").toLowerCase()
    var items = (list || []).filter(function (c) { return !f || c.name.toLowerCase().indexOf(f) >= 0 || c.image.toLowerCase().indexOf(f) >= 0 || c.status.toLowerCase().indexOf(f) >= 0 })
    function k(c) { var v = c[key]; return v === undefined || v === null ? "" : String(v) }
    return items.sort(function (a, b) { return (desc ? -1 : 1) * k(a).localeCompare(k(b)) })
}

// The last 60 readings of every container, as { cpu, mem } in percent.
function addHistory(history, stats) {
    var next = {}
    for (var id in history) next[id] = history[id]
    stats.forEach(function (s) { next[s.id] = (next[s.id] || []).slice(-59).concat([{ cpu: s.cpu_percent, mem: s.memory_percent }]) })
    return next
}

// Only the limit fields that were filled in.
function filledOnly(fields) {
    var out = {}
    for (var k in fields) if (fields[k] !== "") out[k] = fields[k]
    return out
}
