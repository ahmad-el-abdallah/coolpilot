/** Where a dragged display may land. The backend checks the whole arrangement again
 * (desktop/display_layout.py); this keeps what you see while dragging true to it. */
export type Box = { x: number; y: number; width: number; height: number }

const clamp = (v: number, lo: number, hi: number) => Math.max(lo, Math.min(v, hi))
const collide = (a: Box, b: Box) =>
  a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height
/** how much of an edge has to touch, so the mouse finds the way across */
const shared = (a: number, b: number) => Math.max(1, Math.floor(Math.min(a, b) / 8))

/** The nearest place to `box` that touches one of `others` and covers none of them.
 * Edges and centers that are almost in line (within `snap`) line up. */
export function place(box: Box, others: Box[], snap: number): Box {
  if (others.length === 0) return box
  const lineUp = (v: number, size: number, o: number, oSize: number) => {
    const near = [o, o + oSize - size, o + Math.round((oSize - size) / 2)].sort((a, b) => Math.abs(a - v) - Math.abs(b - v))[0]
    return Math.abs(near - v) <= snap ? near : v
  }
  const spots = others.flatMap((o) => {
    const my = shared(box.height, o.height), mx = shared(box.width, o.width)
    const y = clamp(lineUp(box.y, box.height, o.y, o.height), o.y - box.height + my, o.y + o.height - my)
    const x = clamp(lineUp(box.x, box.width, o.x, o.width), o.x - box.width + mx, o.x + o.width - mx)
    return [{ x: o.x + o.width, y }, { x: o.x - box.width, y }, { x, y: o.y + o.height }, { x, y: o.y - box.height }]
  }).map((s) => ({ ...box, x: Math.round(s.x), y: Math.round(s.y) }))
    .filter((s) => !others.some((o) => collide(s, o)))
  const distance = (s: Box) => (s.x - box.x) ** 2 + (s.y - box.y) ** 2
  return spots.sort((a, b) => distance(a) - distance(b))[0] ?? box
}
