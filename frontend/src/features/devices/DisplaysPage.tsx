import { useState } from 'react'
import { api } from '../../shared/api/client'
import { usePoll, useToast } from '../../shared/hooks'
import { Badge, Button, Card, Select } from '../../shared/components'
import { DisplayArrangement, type ArrangeBox } from './DisplayArrangement'
import { KeepDisplayChanges } from './KeepDisplayChanges'
import type { MonitorChange, MonitorInfo, MonitorsState } from './types'

const ORIENTATIONS = ['Landscape', 'Portrait', 'Landscape (flipped)', 'Portrait (flipped)']

const parseMode = (mode: string) => {
  const m = /^(\d+)x(\d+)@([\d.]+)/.exec(mode)
  return { size: m ? `${m[1]}x${m[2]}` : '', width: Number(m?.[1] ?? 1920), height: Number(m?.[2] ?? 1080), rate: Number(m?.[3] ?? 60) }
}

/** The display's size on the desktop: turned if it stands upright, and scaled where the desktop counts that way. */
function desktopSize(m: MonitorInfo, scaled: boolean) {
  const { width, height } = parseMode(m.mode ?? '')
  const by = scaled ? m.scale : 1
  const [w, h] = m.transform % 2 ? [height, width] : [width, height]
  return { width: Math.round(w / by), height: Math.round(h / by) }
}

function boxesOf(monitors: MonitorInfo[], scaled: boolean, moved: Record<string, { x: number; y: number }>): ArrangeBox[] {
  const showing: ArrangeBox[] = monitors.filter((m) => !m.disabled && !m.mirror_of).map((m) => {
    const copies = monitors.filter((c) => c.mirror_of === m.name)
    return {
      name: m.name, ...(moved[m.name] ?? { x: m.x, y: m.y }), ...desktopSize(m, scaled),
      number: [m, ...copies].map((c) => c.number).sort((a, b) => a - b).join(' | '),
      label: copies.length ? 'Same picture' : m.label,
    }
  })
  // displays that are off stand to the right, where turning them on would put them
  let x = Math.max(0, ...showing.map((b) => b.x + b.width))
  const top = Math.min(...showing.map((b) => b.y))
  const off = monitors.filter((m) => m.disabled).map((m) => {
    const box = { name: m.name, x: x + 80, y: Number.isFinite(top) ? top : 0, ...desktopSize(m, scaled), number: String(m.number), label: 'Off', off: true }
    x = box.x + box.width
    return box
  })
  return [...showing, ...off]
}

export function DisplaysPage() {
  const [pending, setPending] = useState(false)
  const { data, setData, refresh } = usePoll<MonitorsState>('/monitors', pending ? 2000 : 5000)
  const toast = useToast()
  const [picked, setPicked] = useState<string | null>(null)
  const [moved, setMoved] = useState<Record<string, { x: number; y: number }>>({})
  const [busy, setBusy] = useState(false)

  const waiting = data?.confirm_seconds != null
  if (waiting !== pending) setPending(waiting)

  const send = async (path: string, body: object = {}) => {
    setBusy(true)
    try {
      const r = await api.post<MonitorsState>(`/monitors/${path}`, body)
      if (r.monitors) setData(r)
      setMoved({})
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
    } finally {
      setBusy(false)
    }
  }
  const change = (...monitors: MonitorChange[]) => send('arrange', { monitors, confirm: true })

  if (!data) return <div className="page"><Card><p className="muted">Loading…</p></Card></div>
  if (!data.available) {
    return (
      <div className="page"><Card title="Displays">
        <p className="muted">CoolPilot can't arrange displays on this desktop. It works on Hyprland, GNOME, KDE Plasma, Sway and X11 desktops.</p>
      </Card></div>
    )
  }

  const { monitors, scaled = true } = data
  const boxes = boxesOf(monitors, scaled, moved)
  const showing = monitors.filter((m) => !m.disabled && !m.mirror_of)
  const selected = monitors.find((m) => m.name === picked && !m.mirror_of) ?? showing.find((m) => m.primary) ?? monitors[0]
  const several = monitors.length > 1
  const isMoved = Object.keys(moved).length > 0

  const now = !several || showing.length === monitors.length ? 'extend'
    : showing.length === 1 && monitors.every((m) => m === showing[0] || m.mirror_of) ? 'duplicate'
      : showing.length === 1 && monitors.every((m) => m === showing[0] || m.disabled) ? `only:${showing[0].name}` : 'mixed'
  const project = (value: string) => {
    const [mode, ...name] = value.split(':')
    send('project', { mode, name: name.join(':') || undefined, confirm: true })
  }

  return (
    <div className="page">
      <Card
        title="Displays" id="display-canvas"
        subtitle={several ? 'Select a display to change its settings. Drag one to where it stands on your desk.' : 'Connect another display and it appears here.'}
      >
        <DisplayArrangement
          boxes={boxes} selected={selected?.name ?? null} onSelect={setPicked}
          onMove={(name, x, y) => setMoved({ ...moved, [name]: { x, y } })}
        />
        <div className="display-actions">
          {isMoved && <>
            <Button kind="primary" disabled={busy} onClick={() => change(...boxes.filter((b) => !b.off).map(({ name, x, y }) => ({ name, x, y })))}>Apply</Button>
            <Button disabled={busy} onClick={() => setMoved({})}>Cancel</Button>
          </>}
          {!isMoved && <Button disabled={busy} onClick={() => send('identify')}>Identify</Button>}
          {several && (
            <select className="select" aria-label="Multiple displays" value={now} disabled={busy} onChange={(e) => project(e.target.value)}>
              {now === 'mixed' && <option value="mixed" disabled>Custom</option>}
              <option value="duplicate">Duplicate these displays</option>
              <option value="extend">Extend these displays</option>
              {monitors.map((m) => <option key={m.name} value={`only:${m.name}`}>Show only on {m.number}</option>)}
            </select>
          )}
        </div>
      </Card>

      {selected && (
        <SelectedDisplay
          key={selected.name} monitor={selected} busy={busy} several={several} change={change}
          sources={monitors.length > 2 ? showing.filter((m) => m !== selected) : []}
        />
      )}

      {data.confirm_seconds != null && (
        <KeepDisplayChanges
          seconds={data.confirm_seconds} busy={busy} onTimeUp={refresh}
          onKeep={() => send('keep')} onRevert={() => send('revert')}
        />
      )}
    </div>
  )
}

function SelectedDisplay({ monitor: m, busy, several, sources, change }: {
  monitor: MonitorInfo; busy: boolean; several: boolean; sources: MonitorInfo[]; change: (c: MonitorChange) => void
}) {
  const title = <>{m.number} · {m.label} {m.primary && several && <Badge tone="good">Main display</Badge>}</>
  if (m.disabled || !m.mode) {
    return (
      <Card title={title} subtitle="This display is off.">
        <Button kind="primary" disabled={busy} onClick={() => change({ name: m.name, enabled: true })}>Turn on</Button>
      </Card>
    )
  }

  const mode = parseMode(m.mode)
  const modes = m.available_modes.map((name) => ({ name, ...parseMode(name) }))
  const sizes = [...new Map(modes.map((x) => [x.size, x])).values()].sort((a, b) => b.width * b.height - a.width * a.height)
  const rates = modes.filter((x) => x.size === mode.size).sort((a, b) => b.rate - a.rate)
  const scales = m.scales[mode.size] ?? [m.scale]
  const scale = scales.find((s) => Math.abs(s - m.scale) < 0.01)
  // a new resolution keeps the refresh rate if it can
  const withSize = (size: string) => modes.filter((x) => x.size === size)
    .sort((a, b) => Math.abs(a.rate - mode.rate) - Math.abs(b.rate - mode.rate))[0].name

  return (
    <Card title={title} subtitle={`${m.name}${m.description && m.description !== m.label ? ` · ${m.description}` : ''}`}>
      {several && !m.primary && (
        <Row label="Main display" help="The one your desktop starts on.">
          <Button disabled={busy} onClick={() => change({ name: m.name, primary: true })}>Make this my main display</Button>
        </Row>
      )}
      {(scales.length > 1 || scale === undefined) && (
        <Row label="Scale" help="Change the size of text, apps and other items.">
          <Select value={String(scale ?? m.scale)} disabled={busy} onChange={(e) => change({ name: m.name, scale: Number(e.target.value) })}>
            {scale === undefined && <option value={String(m.scale)}>{Math.round(m.scale * 100)}%</option>}
            {scales.map((s) => <option key={s} value={String(s)}>{Math.round(s * 100)}%</option>)}
          </Select>
        </Row>
      )}
      <Row label="Display resolution">
        <Select value={mode.size} disabled={busy} onChange={(e) => change({ name: m.name, mode: withSize(e.target.value) })}>
          {sizes.map((x, i) => <option key={x.size} value={x.size}>{x.width} × {x.height}{i === 0 ? ' (Recommended)' : ''}</option>)}
        </Select>
      </Row>
      <Row label="Refresh rate">
        <Select value={m.mode} disabled={busy} onChange={(e) => change({ name: m.name, mode: e.target.value })}>
          {rates.map((x) => <option key={x.name} value={x.name}>{Number(x.rate.toFixed(2))} Hz</option>)}
        </Select>
      </Row>
      <Row label="Display orientation">
        <Select value={String(m.transform)} disabled={busy} onChange={(e) => change({ name: m.name, transform: Number(e.target.value) })}>
          {ORIENTATIONS.map((label, i) => <option key={label} value={i}>{label}</option>)}
        </Select>
      </Row>
      {sources.length > 0 && (
        <Row label="This display">
          <Select value="extend" disabled={busy} onChange={(e) => change(e.target.value === 'off'
            ? { name: m.name, enabled: false } : { name: m.name, mirror_of: e.target.value })}>
            <option value="extend">Extend the desktop to it</option>
            {sources.map((s) => <option key={s.name} value={s.name}>Show the same as {s.number}</option>)}
            <option value="off">Disconnect it</option>
          </Select>
        </Row>
      )}
    </Card>
  )
}

function Row({ label, help, children }: { label: string; help?: string; children: React.ReactNode }) {
  return (
    <div className="setting-row">
      <div className="setting-text"><label>{label}</label>{help && <p className="muted">{help}</p>}</div>
      <div className="setting-control">{children}</div>
    </div>
  )
}
