.pragma library
// The repair report as one standalone page of HTML (frontend/src/features/diagnostics/RepairReportPage.tsx): saved as it is,
// or laid out on paper by Qt's text engine for the PDF. Tables for everything: that engine has no flexbox. Every word that
// comes from the laptop or the owner is escaped.

function esc(v) {
    return String(v === null || v === undefined ? "" : v).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;")
}
function when(t) { return new Date(t * 1000).toLocaleString(Qt.locale(), "MMM d, hh:mm") }
function day(t) { return new Date(t * 1000).toLocaleDateString(Qt.locale(), "MMM d, yyyy") }
function dur(min) { return min < 60 ? Math.round(min) + " min" : (min / 60).toFixed(1) + " h" }
function deg(v) { return v !== null && v !== undefined ? Math.round(v) + "&deg;C" : "&mdash;" }

function table(head, rows) {
    let h = '<table width="100%" cellspacing="0" cellpadding="5" border="0"><tr>'
    for (const c of head) h += '<th align="left" style="color:#555">' + esc(c) + "</th>"
    h += "</tr>"
    for (const r of rows) {
        h += "<tr>"
        for (const c of r) h += '<td style="border-top:1px solid #ddd" valign="top">' + c + "</td>"
        h += "</tr>"
    }
    return h + "</table>"
}
function kv(rows) {
    let h = '<table width="100%" cellspacing="0" cellpadding="5" border="0">'
    for (const r of rows) h += '<tr><th align="left" width="24%" style="color:#555">' + esc(r[0]) + '</th><td style="border-top:1px solid #ddd">' + r[1] + "</td></tr>"
    return h + "</table>"
}

function build(r, symptoms, title) {
    const s = r.summary, d = r.device, w = r.warranty
    const recorded = r.crashes.filter(c => c.recorded)
    const cool = recorded.length > 0 && recorded.every(c => (c.summary.cpu_temp_max || 0) < 90 && (c.summary.gpu_temp_max || 0) < 87)
    let h = '<html><head><meta charset="utf-8"><title>' + esc(title) + '</title></head><body style="font-family:sans-serif;font-size:10pt;color:#111;background:#fff">'
    h += '<h1 style="font-size:18pt;margin-bottom:0">' + esc(title) + "</h1>"
    h += '<p style="color:#666">Generated ' + esc(when(r.generated)) + " by CoolPilot · covers the last " + esc(r.window_days) + " days</p>"

    h += "<h2>Device</h2>"
    const dev = [["Model", esc(d.name) + (d.model && d.model !== d.name ? ' <span style="color:#666">(' + esc(d.model) + ")</span>" : "")],
                 ["Serial number", esc(d.serial || "—")], ["BIOS", esc(d.bios)], ["CPU", esc(d.cpu || "—")]]
    if (d.gpu) dev.push(["GPU", esc(d.gpu)])
    dev.push(["Operating system", esc((d.os || "Linux") + " (kernel " + d.kernel + ")")])
    if (w) dev.push(["Warranty", esc((w.territory ? w.territory + ", " : "") + (w.start ? w.start + " → " : "until ") + w.end + (w.note ? " · " + w.note : ""))])
    h += kv(dev)

    h += "<h2>Symptoms</h2>"
    h += '<p style="background:#f4f4f4">' + esc(symptoms || "Not described.").replace(/\n/g, "<br/>") + "</p>"

    h += "<h2>Summary</h2>"
    const kpi = (label, value, color) => '<td style="border:1px solid #ccc" align="center"><span style="color:#666;font-size:8pt">' + esc(label) + '</span><br/><b style="font-size:14pt;color:' + (color || "#111") + '">' + value + "</b></td>"
    h += '<table width="100%" cellspacing="6" cellpadding="6" border="0"><tr>'
    h += kpi("Sessions", esc(s.sessions))
    h += kpi("Ended in a crash", esc(s.crashes + (s.sessions ? " (" + Math.round(100 * s.crashes / s.sessions) + "%)" : "")), s.crashes ? "#b42318" : "#067647")
    h += kpi("First crash", esc(s.first_crash ? day(s.first_crash) : "—"))
    h += kpi("Last crash", esc(s.last_crash ? day(s.last_crash) : "—"))
    h += kpi("CPU hardware errors (MCE)", esc(r.machine_checks.checked ? r.machine_checks.count : "?"))
    h += "</tr></table>"
    h += "<p>A “crash” is a session that ended without a normal shutdown: the system log stops abruptly (freeze or spontaneous restart). "
         + (s.stability_on ? "A low-power, low-temperature “Stability mode” is currently in use as a workaround to reduce the freezes." : "") + "</p>"

    h += "<h2>Crash timeline</h2>"
    if (r.crashes.length) {
        h += table(["When", "After", "CPU peak", "CPU load", "GPU peak", "Power"], r.crashes.map(c => {
            const head = [esc(when(c.end)), esc(dur(c.minutes))]
            if (!c.recorded) return head.concat(['<span style="color:#666">not recorded (before monitoring started)</span>', "", "", ""])
            return head.concat([deg(c.summary.cpu_temp_max), esc(c.summary.cpu_usage_avg !== null && c.summary.cpu_usage_avg !== undefined ? Math.round(c.summary.cpu_usage_avg) + "%" : "—"),
                                deg(c.summary.gpu_temp_max), c.summary.ac ? "charger" : "battery"])
        }))
    } else h += '<p style="color:#666">No crashes in this period.</p>'
    if (s.excluded > 0)
        h += '<p style="color:#666">' + (s.excluded === 1 ? "1 other session without a normal shutdown was marked by the owner as an intentional power-off and is not counted."
              : s.excluded + " other sessions without a normal shutdown were marked by the owner as intentional power-offs and are not counted.") + "</p>"
    if (s.recorded_crashes > 0)
        h += '<p style="color:#666">For recorded crashes the values are from the last two minutes before the freeze (sampled every 2 s and written to disk).'
             + (cool ? " In every recorded crash the CPU stayed below 90 °C and the GPU below 87 °C, i.e. the machine was not overheating when it stopped." : "") + "</p>"

    h += "<h2>CPU hardware errors (machine checks)</h2>"
    h += "<p>" + esc(!r.machine_checks.checked ? "Could not read the kernel log."
        : r.machine_checks.count === 0 ? "None logged in the last " + r.window_days + " days — the CPU did not report any internal hardware error before the freezes."
        : r.machine_checks.count + " logged:") + "</p>"
    if (r.machine_checks.examples.length) h += '<pre style="font-family:monospace;font-size:8pt">' + esc(r.machine_checks.examples.join("\n")) + "</pre>"

    h += "<h2>Stress tests performed</h2>"
    if (r.tests.length)
        h += table(["When", "Test", "Ran for", "Result"], r.tests.map(t => [esc(when(t.start)), esc(t.test), esc(t.seconds < 90 ? t.seconds + " s" : Math.round(t.seconds / 60) + " min"),
              t.result === "crashed" ? '<b style="color:#b42318">machine crashed</b>' : esc(t.result)]))
    else h += '<p style="color:#666">No stress tests recorded.</p>'

    h += '<p style="color:#666;font-size:8pt">Generated by CoolPilot (github.com/ahmad-el-abdallah/coolpilot) from the laptop\'s own system log and sensor recordings.</p>'
    return h + "</body></html>"
}
