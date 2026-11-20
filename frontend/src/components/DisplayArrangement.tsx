import { useRef, useState } from 'react'

export type ArrangeBox = { name: string; x: number; y: number; width: number; height: number; label: string }

const CW = 760, CH = 340, PAD = 20, MIN_SCALE = 0.04
const SNAP_PX = 14 // screen pixels within which an edge snaps to a neighbour

/** Drag monitor boxes to reposition them; edges snap to other monitors' edges,
 * independently per axis, the way Windows' own display arrangement does. */
export function DisplayArrangement({ boxes, selected, onSelect, onMove }: {
  boxes: ArrangeBox[]
  selected: string | null
  onSelect: (name: string) => void
  onMove: (name: string, x: number, y: number) => void
}) {
  const canvas = useRef<HTMLDivElement>(null)
  const [drag, setDrag] = useState<{ name: string; startClientX: number; startClientY: number; startX: number; startY: number } | null>(null)

  if (boxes.length === 0) return <p className="muted">No enabled displays to arrange.</p>

  const minX = Math.min(...boxes.map((b) => b.x))
  const minY = Math.min(...boxes.map((b) => b.y))
  const maxX = Math.max(...boxes.map((b) => b.x + b.width))
  const maxY = Math.max(...boxes.map((b) => b.y + b.height))
  const scale = Math.max(MIN_SCALE, Math.min((CW - 2 * PAD) / (maxX - minX || 1), (CH - 2 * PAD) / (maxY - minY || 1), 0.3))

  const left = (b: ArrangeBox) => PAD + (b.x - minX) * scale
  const top = (b: ArrangeBox) => PAD + (b.y - minY) * scale

  const snap = (name: string, rawX: number, rawY: number): [number, number] => {
    const me = boxes.find((b) => b.name === name)!
    const others = boxes.filter((b) => b.name !== name)
    const thresholdWorld = SNAP_PX / scale
    const snapAxis = (value: number, size: number, otherValue: (b: ArrangeBox) => number, otherSize: (b: ArrangeBox) => number) => {
      let best = value, bestDist = thresholdWorld
      for (const o of others) {
        const candidates = [otherValue(o) - size, otherValue(o) + otherSize(o), otherValue(o), otherValue(o) + otherSize(o) - size]
        for (const c of candidates) {
          const d = Math.abs(c - value)
          if (d < bestDist) { best = c; bestDist = d }
        }
      }
      return best
    }
    const x = snapAxis(rawX, me.width, (b) => b.x, (b) => b.width)
    const y = snapAxis(rawY, me.height, (b) => b.y, (b) => b.height)
    return [Math.round(x), Math.round(y)]
  }

  const onPointerMove = (e: React.PointerEvent) => {
    if (!drag || !canvas.current) return
    const r = canvas.current.getBoundingClientRect()
    const canvasScale = r.width / CW
    const dx = (e.clientX - drag.startClientX) / canvasScale / scale
    const dy = (e.clientY - drag.startClientY) / canvasScale / scale
    const [x, y] = snap(drag.name, Math.round(drag.startX + dx), Math.round(drag.startY + dy))
    onMove(drag.name, x, y)
  }

  return (
    <div
      ref={canvas} className="display-canvas" style={{ width: CW, height: CH }}
      onPointerMove={onPointerMove} onPointerUp={() => setDrag(null)} onPointerLeave={() => setDrag(null)}
    >
      {boxes.map((b) => (
        <div
          key={b.name}
          className={`display-box ${selected === b.name ? 'selected' : ''} ${drag?.name === b.name ? 'dragging' : ''}`}
          style={{ left: left(b), top: top(b), width: b.width * scale, height: b.height * scale }}
          onPointerDown={(e) => {
            (e.target as Element).setPointerCapture?.(e.pointerId)
            onSelect(b.name)
            setDrag({ name: b.name, startClientX: e.clientX, startClientY: e.clientY, startX: b.x, startY: b.y })
          }}
        >
          <span>{b.label}</span>
        </div>
      ))}
    </div>
  )
}
