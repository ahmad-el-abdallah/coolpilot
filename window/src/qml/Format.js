.pragma library
// The words for numbers, dates and results, the same on every page.

function temp(v) { return v === null || v === undefined ? "—" : Math.round(v) + "°C" }
function ghz(mhz) { return mhz === null || mhz === undefined ? "—" : (mhz / 1000).toFixed(2) + " GHz" }
function watts(v) { return v === null || v === undefined ? "—" : v.toFixed(1) + " W" }
function pct(v) { return v === null || v === undefined ? "—" : Math.round(v) + "%" }
// A setting's number in its own unit; clock speeds arrive in MHz and are written in GHz.
function withUnit(v, unit) { return unit === "MHz" ? ghz(v) : unit ? v + " " + unit : String(v) }
function rpm(v) { return v === null || v === undefined ? "—" : v + " rpm" }
// The colour a temperature gets: "good", "warn", "bad" or ""
function tempTone(t) { return t === null || t === undefined ? "" : t >= 90 ? "bad" : t >= 80 ? "warn" : "good" }

// Plain words for the modes
var MODE_LABELS = { quiet: "Silent", balanced: "Balanced", performance: "Turbo" }

// What an action did, from the service's {setting: "ok" | "ok: note" | "skipped: why" | error}.
// `only` limits the notes to the settings the action was about.
function summarize(results, only, labels) {
    const failed = [], notes = []
    for (const k in (results || {})) {
        const v = String(results[k])
        const name = labels && labels[k] ? labels[k] : k
        if (v === "ok" || v === "not supported") continue
        if (v.indexOf("ok:") === 0 || v.indexOf("skipped") === 0) {
            if (!only || only.indexOf(k) >= 0) notes.push(name + ": " + v.replace(/^ok: /, "").replace(/^skipped: /, ""))
        } else failed.push(name + ": " + v)
    }
    return { failed: failed, notes: notes }
}

function dateTime(t) { return new Date(t * 1000).toLocaleString(Qt.locale(), "MMM d, hh:mm") }
function dateOnly(t) { return new Date(t * 1000).toLocaleDateString(Qt.locale(), "MMM d, yyyy") }
function duration(min) { return min < 60 ? Math.round(min) + " min" : (min / 60).toFixed(1) + " h" }
