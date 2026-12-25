.pragma library
// The words for numbers, as in frontend/src/shared/format.ts.

function temp(v) { return v === null || v === undefined ? "—" : Math.round(v) + "°C" }
function ghz(mhz) { return mhz === null || mhz === undefined ? "—" : (mhz / 1000).toFixed(2) + " GHz" }
function watts(v) { return v === null || v === undefined ? "—" : v.toFixed(1) + " W" }
function pct(v) { return v === null || v === undefined ? "—" : Math.round(v) + "%" }
function rpm(v) { return v === null || v === undefined ? "—" : v + " rpm" }
// "good", "warn", "bad" or "" like tempTone()
function tempTone(t) { return t === null || t === undefined ? "" : t >= 90 ? "bad" : t >= 80 ? "warn" : "good" }
