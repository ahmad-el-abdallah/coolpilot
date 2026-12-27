.pragma library
// The arithmetic of a time chart (frontend/src/features/diagnostics/LineChart.tsx): nice axis steps, clock-friendly time
// steps, and the lines drawn as one path with a break wherever the laptop was off.

// Round numbers for the up-and-down axis.
function niceTicks(lo, hi, n) {
    n = n || 4
    const span = (hi - lo) || 1
    const raw = span / n
    const mag = Math.pow(10, Math.floor(Math.log(raw) / Math.LN10))
    const steps = [1, 2, 2.5, 5, 10].map(m => m * mag)
    let step = raw
    for (const s of steps) if (span / s <= n) { step = s; break }
    const out = []
    for (let v = Math.ceil(lo / step) * step; v <= hi + 1e-9; v += step) out.push(Number(v.toFixed(6)))
    return out
}

// Time steps from 30 s to a week, aligned to local time.
function timeTicks(from, to, max) {
    const steps = [30, 60, 120, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200, 86400, 172800, 604800]
    let step = steps[steps.length - 1]
    for (const s of steps) if ((to - from) / s <= max) { step = s; break }
    const tz = new Date(from * 1000).getTimezoneOffset() * 60
    const out = []
    for (let t = Math.ceil((from - tz) / step) * step + tz; t < to; t += step) if (t > from) out.push(t)
    return out
}

function pad(n) { return (n < 10 ? "0" : "") + n }
// A time on the axis: seconds for minutes of data, the clock for a day or two, the date beyond.
function timeLabel(t, span) {
    const d = new Date(t * 1000)
    if (span <= 600) return pad(d.getHours()) + ":" + pad(d.getMinutes()) + ":" + pad(d.getSeconds())
    if (span <= 2 * 86400) return pad(d.getHours()) + ":" + pad(d.getMinutes())
    return ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"][d.getMonth()] + " " + d.getDate()
}

// The lowest and highest value of the axis for these series.
function range(series, zeroBased) {
    let lo = Infinity, hi = -Infinity
    for (const s of series) for (const v of s.values) if (v !== null && v !== undefined) { if (v < lo) lo = v; if (v > hi) hi = v }
    if (!isFinite(lo)) { lo = 0; hi = 1 }
    if (zeroBased) lo = 0
    const pad = ((hi - lo) * 0.12) || 1
    if (!zeroBased) lo = Math.max(0, lo - pad)
    return { lo: lo, hi: hi + pad }
}

// One SVG path for a line: it starts again after a gap longer than 2.5 buckets, and after a missing value.
function linePath(times, values, bucket, fx, fy) {
    let d = ""
    let prev = null
    for (let i = 0; i < values.length; ++i) {
        const v = values[i]
        if (v === null || v === undefined) { prev = null; continue }
        const gap = prev !== null && times[i] - prev > bucket * 2.5
        d += (d && !gap && prev !== null ? "L" : "M") + fx(times[i]).toFixed(1) + "," + fy(v).toFixed(1)
        prev = times[i]
    }
    return d
}

// Consecutive buckets where Stability mode was on, as bands.
function stabilityBands(points, bucket) {
    const out = []
    for (const p of points) {
        if ((p.stab || 0) < 0.5) continue
        const last = out[out.length - 1]
        if (last && p.t - last.to <= bucket * 1.5) last.to = p.t + bucket
        else out.push({ from: p.t, to: p.t + bucket })
    }
    return out
}

// The point nearest to time t, or -1 if none is near enough to count.
function nearest(times, t, bucket, span) {
    if (!times.length) return -1
    let best = 0
    for (let i = 1; i < times.length; ++i) if (Math.abs(times[i] - t) < Math.abs(times[best] - t)) best = i
    return Math.abs(times[best] - t) < Math.max(bucket * 3, span / 40) ? best : -1
}
