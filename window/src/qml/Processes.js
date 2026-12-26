.pragma library

// The rows of the Processes table: filtered by name, command or PID, then sorted by one column.
function visibleRows(list, text, key, desc) {
    var f = (text || "").toLowerCase()
    var rows = (list || []).filter(function (p) {
        return f === "" || p.name.toLowerCase().indexOf(f) >= 0 || p.cmdline.toLowerCase().indexOf(f) >= 0 || String(p.pid).indexOf(f) >= 0
    })
    rows.sort(function (a, b) {
        var av = a[key], bv = b[key]
        if (av === bv) return 0
        return (av > bv ? 1 : -1) * (desc ? -1 : 1)
    })
    return rows
}
