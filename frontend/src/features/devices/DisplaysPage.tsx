import { useMemo, useState } from 'react'
import { api } from '../../shared/api/client'
import { usePoll, useToast } from '../../shared/hooks'
import { Badge, Button, Card, Segmented, Slider, Toggle } from '../../shared/components'
import { DisplayArrangement, type ArrangeBox } from './DisplayArrangement'
import type { MonitorArrangeItem, MonitorInfo, MonitorsState } from './types'

const ROTATIONS = ['0', '1', '2', '3'] as const
const ROTATION_LABELS: Record<string, string> = { '0': '0°', '1': '90°', '2': '180°', '3': '270°' }

function modeSize(mode: string, fallback: [number, number]): [number, number] {
  const m = /^(\d+)x(\d+)@/.exec(mode)
  return m ? [Number(m[1]), Number(m[2])] : fallback
}

/** The mode string (as it appears in available_modes, e.g. "1920x1080@60.00Hz")
 * that matches what's actually running right now - not just the first option
 * in the list - so a draft starts from the monitor's real current Hz instead
 * of silently resetting it. Matches by nearest Hz rather than an exact string,
 * since the live refresh rate and the mode list can round slightly differently. */
function currentMode(m: MonitorInfo): string {
  if (m.refresh_rate == null) return m.available_modes[0] ?? 'preferred'
  let best: string | null = null
  let bestDiff = Infinity
  for (const mo of m.available_modes) {
    const parsed = /^(\d+)x(\d+)@([\d.]+)Hz$/.exec(mo)
    if (!parsed || Number(parsed[1]) !== m.width || Number(parsed[2]) !== m.height) continue
    const diff = Math.abs(Number(parsed[3]) - m.refresh_rate)
    if (diff < bestDiff) { best = mo; bestDiff = diff }
  }
  return best ?? m.available_modes[0] ?? 'preferred'
}

function draftFrom(monitors: MonitorInfo[], primary: string | null): Record<string, MonitorArrangeItem> {
  const out: Record<string, MonitorArrangeItem> = {}
  for (const m of monitors) {
    out[m.name] = {
      name: m.name, enabled: !m.disabled, x: m.x, y: m.y,
      mode: currentMode(m), scale: m.scale, transform: m.transform,
      primary: primary ? m.name === primary : m.focused, mirror_of: m.mirror_of,
    }
  }
  return out
}

export function DisplaysPage() {
  const { data, setData, refresh } = usePoll<MonitorsState>('/monitors', 20000)
  const toast = useToast()
  const [draft, setDraft] = useState<Record<string, MonitorArrangeItem> | null>(null)
  const [selected, setSelected] = useState<string | null>(null)
  const [busy, setBusy] = useState(false)

  const items = draft ?? (data?.available ? draftFrom(data.monitors, null) : {})
  const byName = useMemo(() => Object.fromEntries((data?.monitors ?? []).map((m) => [m.name, m])), [data])

  const patch = (name: string, p: Partial<MonitorArrangeItem>) => {
    setDraft({ ...items, [name]: { ...items[name], ...p } })
  }

  const boxes: ArrangeBox[] = Object.values(items)
    .filter((m) => m.enabled && !m.mirror_of)
    .map((m) => {
      const live = byName[m.name]
      let [w, h] = modeSize(m.mode, [live?.width ?? 1920, live?.height ?? 1080])
      if (m.transform === 1 || m.transform === 3) [w, h] = [h, w]
      return { name: m.name, x: m.x, y: m.y, width: w, height: h, label: m.name }
    })

  const apply = async () => {
    setBusy(true)
    try {
      const body = { monitors: Object.values(items) }
      const r = await api.post<MonitorsState>('/monitors/arrange', body)
      setData(r)
      setDraft(null)
      toast('ok', 'Arrangement applied')
      return r
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
    } finally {
      setBusy(false)
    }
  }

  if (!data) return <div className="page"><Card><p className="muted">Loading…</p></Card></div>
  if (!data.available) {
    return <div className="page"><Card title="Displays"><p className="muted">Not supported — this isn't a Hyprland session.</p></Card></div>
  }

  const sel = selected ? items[selected] : null
  const selLive = selected ? byName[selected] : null
  const others = Object.values(items).filter((m) => m.name !== selected)
  const disabledOnes = Object.values(items).filter((m) => !m.enabled)

  return (
    <div className="page">
      <Card
        title="Displays" id="display-canvas"
        subtitle="Drag a monitor to reposition it — edges snap to its neighbours, like Windows' own display settings."
        actions={<>
          <Button onClick={() => setDraft(null)} disabled={!draft || busy}>Reset</Button>
          <Button kind="primary" onClick={apply} disabled={!draft || busy}>Apply arrangement</Button>
        </>}
      >
        <DisplayArrangement boxes={boxes} selected={selected} onSelect={setSelected} onMove={(name, x, y) => patch(name, { x, y })} />

        {disabledOnes.length > 0 && (
          <div className="display-tray">
            <span className="muted">Disabled:</span>
            {disabledOnes.map((m) => (
              <Button key={m.name} kind="ghost" onClick={() => patch(m.name, { enabled: true, x: 0, y: 0 })}>
                Enable {m.name}
              </Button>
            ))}
          </div>
        )}

        {sel && selLive && (
          <div className="display-detail">
            <div className="setting-row">
              <div className="setting-text"><label>{sel.name}</label><p className="muted">{selLive.description}</p></div>
              <div className="setting-control">
                <label className="inline">Enabled <Toggle checked={sel.enabled} onChange={(v) => patch(sel.name, { enabled: v })} /></label>
              </div>
            </div>
            {sel.enabled && !sel.mirror_of && (
              <>
                <div className="setting-row">
                  <div className="setting-text"><label>Resolution</label></div>
                  <div className="setting-control">
                    <select value={sel.mode} onChange={(e) => patch(sel.name, { mode: e.target.value })}>
                      <option value="preferred">Preferred</option>
                      {selLive.available_modes.map((mo) => <option key={mo} value={mo}>{mo.replace('Hz', '')}</option>)}
                    </select>
                  </div>
                </div>
                <div className="setting-row">
                  <div className="setting-text"><label>Scale</label></div>
                  <div className="setting-control">
                    <Slider value={sel.scale} min={0.5} max={3} step={0.05} format={(v) => `${v.toFixed(2)}×`}
                      onCommit={(v) => patch(sel.name, { scale: v })} />
                  </div>
                </div>
                <div className="setting-row">
                  <div className="setting-text"><label>Rotation</label></div>
                  <div className="setting-control">
                    <Segmented value={String(sel.transform)} options={[...ROTATIONS]} labels={ROTATION_LABELS}
                      onChange={(v) => patch(sel.name, { transform: Number(v) })} />
                  </div>
                </div>
                <div className="setting-row">
                  <div className="setting-text"><label>Primary</label><p className="muted">A CoolPilot-only preference, not a Hyprland concept.</p></div>
                  <div className="setting-control">
                    {sel.primary ? <Badge tone="good">● primary</Badge>
                      : <Button kind="ghost" onClick={() => patch(sel.name, { primary: true })}>Set as primary</Button>}
                  </div>
                </div>
                {others.length > 0 && (
                  <div className="setting-row">
                    <div className="setting-text"><label>Mirror onto</label></div>
                    <div className="setting-control">
                      <select value="" onChange={(e) => e.target.value && patch(sel.name, { mirror_of: e.target.value })}>
                        <option value="">Off</option>
                        {others.filter((o) => o.enabled).map((o) => <option key={o.name} value={o.name}>{o.name}</option>)}
                      </select>
                    </div>
                  </div>
                )}
              </>
            )}
            {sel.mirror_of && (
              <div className="setting-row">
                <div className="setting-text"><label>Mirroring</label><p className="muted">Showing the same image as {sel.mirror_of}.</p></div>
                <div className="setting-control">
                  <Button kind="ghost" onClick={() => patch(sel.name, { mirror_of: null })}>Stop mirroring</Button>
                </div>
              </div>
            )}
          </div>
        )}
      </Card>
    </div>
  )
}
