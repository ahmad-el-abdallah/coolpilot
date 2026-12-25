import { useRef, useState } from 'react'
import { place, type Box } from './displayPlacement'

export type ArrangeBox = Box & { name: string; number: string; label: string; off?: boolean }

const CW = 760, CH = 300, PAD = 28 // the canvas in its own units; CSS stretches it to the page
const MAX_ZOOM = 0.1
const SNAP = 12 // canvas units within which edges line up

type View = { zoom: number; left: number; top: number }
type Drag = { name: string; clientX: number; clientY: number; from: Box; now: Box; view: View; moved: boolean }

function fit(boxes: Box[]): View {
  const minX = Math.min(...boxes.map((b) => b.x)), maxX = Math.max(...boxes.map((b) => b.x + b.width))
  const minY = Math.min(...boxes.map((b) => b.y)), maxY = Math.max(...boxes.map((b) => b.y + b.height))
  const zoom = Math.min((CW - 2 * PAD) / (maxX - minX), (CH - 2 * PAD) / (maxY - minY), MAX_ZOOM)
  return { zoom, left: CW / 2 - ((minX + maxX) / 2) * zoom, top: CH / 2 - ((minY + maxY) / 2) * zoom }
}

/** The numbered displays. Click one to select it; drag it to where it stands on the desk. */
export function DisplayArrangement({ boxes, selected, onSelect, onMove }: {
  boxes: ArrangeBox[]
  selected: string | null
  onSelect: (name: string) => void
  onMove: (name: string, x: number, y: number) => void
}) {
  const canvas = useRef<HTMLDivElement>(null)
  const [drag, setDrag] = useState<Drag | null>(null)
  if (boxes.length === 0) return null

  // the view stands still during a drag, or the display would slide away from under the pointer
  const view = drag?.view ?? fit(boxes)
  const others = (name: string) => boxes.filter((b) => b.name !== name && !b.off)
  const landed = (d: Drag) => place(d.now, others(d.name), SNAP / d.view.zoom)

  const onPointerMove = (e: React.PointerEvent) => {
    if (!drag || !canvas.current) return
    const perUnit = (canvas.current.getBoundingClientRect().width / CW) * drag.view.zoom
    const dx = (e.clientX - drag.clientX) / perUnit, dy = (e.clientY - drag.clientY) / perUnit
    const moved = drag.moved || Math.hypot(e.clientX - drag.clientX, e.clientY - drag.clientY) > 4
    setDrag({ ...drag, moved, now: { ...drag.from, x: drag.from.x + dx, y: drag.from.y + dy } })
  }
  const drop = () => {
    if (drag?.moved) {
      const spot = landed(drag)
      if (spot.x !== drag.from.x || spot.y !== drag.from.y) onMove(drag.name, spot.x, spot.y)
    }
    setDrag(null)
  }

  return (
    <div ref={canvas} className="display-canvas" onPointerMove={onPointerMove} onPointerUp={drop} onPointerCancel={() => setDrag(null)}>
      {boxes.map((b) => {
        const at = drag?.name === b.name && drag.moved ? drag.now : b
        return (
          <button
            key={b.name} type="button" aria-pressed={selected === b.name} aria-label={`Display ${b.number}, ${b.label}${b.off ? ', off' : ''}`}
            className={`display-box ${selected === b.name ? 'selected' : ''} ${drag?.name === b.name && drag.moved ? 'dragging' : ''} ${b.off ? 'off' : ''}`}
            style={{
              left: `${((view.left + at.x * view.zoom) / CW) * 100}%`, top: `${((view.top + at.y * view.zoom) / CH) * 100}%`,
              width: `${((b.width * view.zoom) / CW) * 100}%`, height: `${((b.height * view.zoom) / CH) * 100}%`,
            }}
            onClick={() => onSelect(b.name)}
            onPointerDown={(e) => {
              onSelect(b.name)
              if (b.off || others(b.name).length === 0) return
              e.currentTarget.setPointerCapture(e.pointerId)
              const from = { x: b.x, y: b.y, width: b.width, height: b.height }
              setDrag({ name: b.name, clientX: e.clientX, clientY: e.clientY, from, now: from, view, moved: false })
            }}
          >
            <b>{b.number}</b>
            <span>{b.label}</span>
          </button>
        )
      })}
    </div>
  )
}
