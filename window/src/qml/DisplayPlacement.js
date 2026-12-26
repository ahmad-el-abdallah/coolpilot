.pragma library
// Where a dragged display may land, and what each display looks like on the desk
// (frontend/src/features/devices/displayPlacement.ts and DisplaysPage.tsx). The service checks the whole
// arrangement again (desktop/display_layout.py); this keeps what you see while dragging true to it.

function clamp(v, lo, hi) { return Math.max(lo, Math.min(v, hi)) }
function collide(a, b) { return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height }
// how much of an edge has to touch, so the mouse finds the way across
function shared(a, b) { return Math.max(1, Math.floor(Math.min(a, b) / 8)) }

// The nearest place to `box` that touches one of `others` and covers none of them.
// Edges and centres that are almost in line (within `snap`) line up.
function place(box, others, snap) {
    if (others.length === 0) return box
    function lineUp(v, size, o, oSize) {
        const near = [o, o + oSize - size, o + Math.round((oSize - size) / 2)].sort((a, b) => Math.abs(a - v) - Math.abs(b - v))[0]
        return Math.abs(near - v) <= snap ? near : v
    }
    let spots = []
    for (const o of others) {
        const my = shared(box.height, o.height), mx = shared(box.width, o.width)
        const y = clamp(lineUp(box.y, box.height, o.y, o.height), o.y - box.height + my, o.y + o.height - my)
        const x = clamp(lineUp(box.x, box.width, o.x, o.width), o.x - box.width + mx, o.x + o.width - mx)
        spots.push({ x: o.x + o.width, y: y }, { x: o.x - box.width, y: y }, { x: x, y: o.y + o.height }, { x: x, y: o.y - box.height })
    }
    spots = spots.map(s => ({ x: Math.round(s.x), y: Math.round(s.y), width: box.width, height: box.height }))
                 .filter(s => !others.some(o => collide(s, o)))
    const distance = s => (s.x - box.x) * (s.x - box.x) + (s.y - box.y) * (s.y - box.y)
    spots.sort((a, b) => distance(a) - distance(b))
    return spots.length ? spots[0] : box
}

// "1920x1080@144.00Hz" -> its parts
function parseMode(mode) {
    const m = /^(\d+)x(\d+)@([\d.]+)/.exec(mode || "")
    return { size: m ? m[1] + "x" + m[2] : "", width: Number(m ? m[1] : 1920), height: Number(m ? m[2] : 1080), rate: Number(m ? m[3] : 60) }
}

// The display's size on the desktop: turned if it stands upright, and scaled where the desktop counts that way.
function desktopSize(m, scaled) {
    const p = parseMode(m.mode)
    const by = scaled ? m.scale : 1
    const wh = m.transform % 2 ? [p.height, p.width] : [p.width, p.height]
    return { width: Math.round(wh[0] / by), height: Math.round(wh[1] / by) }
}

// What the canvas draws: the displays that are on, then those that are off to the right.
function boxesOf(monitors, scaled) {
    const showing = monitors.filter(m => !m.disabled && !m.mirror_of).map(m => {
        const copies = monitors.filter(c => c.mirror_of === m.name)
        const size = desktopSize(m, scaled)
        return { name: m.name, x: m.x, y: m.y, width: size.width, height: size.height, off: false,
                 number: [m].concat(copies).map(c => c.number).sort((a, b) => a - b).join(" | "),
                 label: copies.length ? "Same picture" : m.label }
    })
    let x = Math.max(0, ...showing.map(b => b.x + b.width))
    const top = Math.min(...showing.map(b => b.y))
    const off = []
    for (const m of monitors.filter(m => m.disabled)) {
        const size = desktopSize(m, scaled)
        const box = { name: m.name, x: x + 80, y: isFinite(top) ? top : 0, width: size.width, height: size.height, number: String(m.number), label: "Off", off: true }
        x = box.x + box.width
        off.push(box)
    }
    return showing.concat(off)
}

// How the boxes are fitted into a canvas of cw x ch units.
function fit(boxes, cw, ch, pad, maxZoom) {
    const minX = Math.min(...boxes.map(b => b.x)), maxX = Math.max(...boxes.map(b => b.x + b.width))
    const minY = Math.min(...boxes.map(b => b.y)), maxY = Math.max(...boxes.map(b => b.y + b.height))
    const zoom = Math.min((cw - 2 * pad) / (maxX - minX), (ch - 2 * pad) / (maxY - minY), maxZoom)
    return { zoom: zoom, left: cw / 2 - ((minX + maxX) / 2) * zoom, top: ch / 2 - ((minY + maxY) / 2) * zoom }
}
