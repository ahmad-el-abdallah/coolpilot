import { useRef, useState } from 'react'
import { api } from '../../shared/api/client'
import { usePoll, useToast } from '../../shared/hooks'
import { Card } from '../../shared/components'
import type { WorkspacesState, WorkspaceWindow } from './types'

type Drag = { address: string; title: string; from: number; x: number; y: number }

export function WorkspacesPage() {
  const { data, setData, refresh } = usePoll<WorkspacesState>('/workspaces', 3000)
  const toast = useToast()
  const [drag, setDrag] = useState<Drag | null>(null)
  const [moving, setMoving] = useState<string | null>(null)
  const slotRefs = useRef<Record<number, HTMLDivElement | null>>({})

  const switchTo = async (id: number) => {
    try {
      setData(await api.post<WorkspacesState>('/workspaces/switch', { workspace: id }))
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
    }
  }

  const moveTo = async (address: string, id: number, follow = false) => {
    try {
      setData(await api.post<WorkspacesState>('/workspaces/move', { address, workspace: id, follow }))
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
    }
  }

  const onPointerMove = (e: React.PointerEvent) => {
    if (drag) setDrag({ ...drag, x: e.clientX, y: e.clientY })
  }
  const onPointerUp = (e: React.PointerEvent) => {
    if (!drag) return
    const target = Object.entries(slotRefs.current).find(([, el]) => {
      if (!el) return false
      const r = el.getBoundingClientRect()
      return e.clientX >= r.left && e.clientX <= r.right && e.clientY >= r.top && e.clientY <= r.bottom
    })
    setDrag(null)
    if (target && Number(target[0]) !== drag.from) moveTo(drag.address, Number(target[0]))
  }

  if (!data) return <div className="page"><Card><p className="muted">Loading…</p></Card></div>
  if (!data.available) {
    return <div className="page"><Card title="Workspaces"><p className="muted">Not supported — this isn't a Hyprland session.</p></Card></div>
  }

  return (
    <div className="page" onPointerMove={onPointerMove} onPointerUp={onPointerUp}>
      <Card
        title="Workspaces" id="workspace-grid"
        subtitle="Click a workspace to switch to it, or drag a window card to move it to another one."
      >
        <div className="workspace-grid">
          {data.workspaces.map((ws) => (
            <div
              key={ws.id} ref={(el) => { slotRefs.current[ws.id] = el }}
              className={`workspace-slot ${ws.active ? 'active' : ''}`}
              onClick={() => switchTo(ws.id)}
            >
              <header>{ws.id}{ws.monitor && <span className="muted"> · {ws.monitor}</span>}</header>
              {ws.windows.map((w: WorkspaceWindow) => (
                <div
                  key={w.address} className="window-card"
                  onPointerDown={(e) => {
                    e.stopPropagation()
                    ;(e.target as Element).setPointerCapture?.(e.pointerId)
                    setDrag({ address: w.address, title: w.title || w.class, from: ws.id, x: e.clientX, y: e.clientY })
                  }}
                >
                  <span>{w.title || w.class}</span>
                  <button
                    type="button" className="window-move"
                    onClick={(e) => { e.stopPropagation(); setMoving(moving === w.address ? null : w.address) }}
                  >⋯</button>
                  {moving === w.address && (
                    <select
                      autoFocus value="" onClick={(e) => e.stopPropagation()}
                      onChange={(e) => { setMoving(null); if (e.target.value) moveTo(w.address, Number(e.target.value)) }}
                    >
                      <option value="">Move to…</option>
                      {data.workspaces.filter((o) => o.id !== ws.id).map((o) => (
                        <option key={o.id} value={o.id}>Workspace {o.id}</option>
                      ))}
                    </select>
                  )}
                </div>
              ))}
            </div>
          ))}
        </div>
      </Card>
      {drag && <div className="drag-ghost" style={{ left: drag.x, top: drag.y }}>{drag.title}</div>}
    </div>
  )
}
