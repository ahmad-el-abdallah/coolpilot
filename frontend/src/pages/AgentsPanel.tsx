import { useEffect, useRef, useState } from 'react'
import { api, type AgentsPanelOption, type AgentsPanelState } from '../api'
import { Badge, Button, Card, Slider, Toggle } from '../components/ui'
import { usePoll, useToast } from '../hooks'

const GROUPS: { id: AgentsPanelOption['group']; title: string; subtitle: string }[] = [
  { id: 'size', title: 'Size and spacing', subtitle: 'How big each usage line is in the panel that opens from the Agents icon.' },
  { id: 'show', title: 'What each line shows', subtitle: 'Turn parts of the line on or off.' },
  { id: 'color', title: 'Colors and warning', subtitle: 'Leave a color on the theme default to follow your Omarchy theme.' },
  { id: 'agents', title: 'Refresh', subtitle: 'How often usage is checked in the background.' },
]

// A native color picker that saves when the picker closes (the native `change` event), not on every
// step of the drag, which is what React's onChange follows.
function ColorField({ value, custom, disabled, onCommit, onClear }: {
  value: string; custom: boolean; disabled?: boolean; onCommit: (v: string) => void; onClear: () => void
}) {
  const [local, setLocal] = useState(value || '#ffffff')
  useEffect(() => setLocal(value || '#ffffff'), [value])
  const ref = useRef<HTMLInputElement>(null)
  useEffect(() => {
    const el = ref.current
    if (!el) return
    const done = () => { if (el.value !== (value || '#ffffff')) onCommit(el.value) }
    el.addEventListener('change', done)
    return () => el.removeEventListener('change', done)
  }, [value, onCommit])
  return (
    <div className="row">
      <input ref={ref} type="color" value={local} disabled={disabled} aria-label="Color"
        onChange={(e) => setLocal(e.target.value)} />
      {custom ? <Button size="sm" disabled={disabled} onClick={onClear}>Use theme default</Button> : <span className="muted">Theme default</span>}
    </div>
  )
}

export function AgentsPanel() {
  const { data, setData, refresh } = usePoll<AgentsPanelState>('/agents-panel', 10000)
  const toast = useToast()

  const save = async (body: object, msg: string) => {
    try {
      setData(await api.post<AgentsPanelState>('/agents-panel', body))
      toast('ok', msg)
      return true
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
      return false
    }
  }

  if (!data) return <div className="page"><Card><p className="muted">Loading…</p></Card></div>
  const off = !data.active
  const opt = (key: string) => data.options.find((o) => o.key === key)!
  const num = (key: string) => Number(opt(key).value)
  const color = (key: string, fallback: string) => String(opt(key).value) || fallback

  // The panel's own look, drawn with the current values (the real one follows your theme's colors).
  const warnAt = num('warnPercent')
  const rows = [{ title: 'Session', pct: 18, left: '4h 18m' }, { title: 'Weekly', pct: 49, left: '20h 58m' }, { title: 'Weekly (busy)', pct: Math.max(warnAt, 92), left: '1d 2h' }]
  const preview = (
    <div className="agents-preview" style={{ display: 'grid', gap: num('rowSpacing'), padding: 18, borderRadius: 10, background: '#0e1018', color: '#dfe6ee', maxWidth: 520 }}>
      {rows.map((r) => {
        const hot = r.pct >= warnAt
        return (
          <div key={r.title} style={{ display: 'flex', alignItems: 'center', gap: 14, fontSize: num('rowFontSize') }}>
            <span style={{ width: 110 }}>{r.title}</span>
            <span style={{ flex: 1, height: num('meterThickness'), borderRadius: 99, background: 'rgba(255,255,255,0.12)', overflow: 'hidden' }}>
              <span style={{ display: 'block', height: '100%', width: `${r.pct}%`, background: hot ? color('warnColor', '#a55555') : color('barColor', '#dfe6ee') }} />
            </span>
            {opt('showPercent').value && (
              <span style={{ fontSize: num('percentFontSize'), fontWeight: opt('percentBold').value ? 700 : 400, minWidth: 48, textAlign: 'right',
                color: hot ? color('warnColor', '#a55555') : color('percentColor', '#dfe6ee') }}>{r.pct}%</span>
            )}
            {opt('showReset').value && <span style={{ minWidth: 64, textAlign: 'right', color: '#8b93a7' }}>{r.left}</span>}
          </div>
        )
      })}
    </div>
  )

  const control = (o: AgentsPanelOption) => {
    const set = (v: unknown, msg: string) => save({ options: { [o.key]: v } }, msg)
    if (o.kind === 'bool') {
      return <Toggle checked={Boolean(o.value)} disabled={off} label={o.label} onChange={(v) => set(v, `${o.label}: ${v ? 'on' : 'off'}`)} />
    }
    if (o.kind === 'color') {
      return <ColorField value={String(o.value)} custom={o.custom} disabled={off}
        onCommit={(v) => set(v, `${o.label} changed`)} onClear={() => set(null, `${o.label}: back to the theme default`)} />
    }
    return (
      <div style={{ flex: 1, maxWidth: 320 }}>
        <Slider value={Number(o.value)} min={o.min!} max={o.max!} step={o.key === 'refreshIntervalSec' ? 30 : 1} disabled={off}
          format={(v) => `${v}${o.unit ?? ''}`} onCommit={(v) => set(v, `${o.label}: ${v}${o.unit ?? ''}`)} />
      </div>
    )
  }

  return (
    <div className="page">
      <Card
        title="Agents panel"
        subtitle="The usage panel behind the Agents icon in your Omarchy top bar. Changes apply to it right away — no restart."
        actions={<Button disabled={off || !data.options.some((o) => o.custom && o.group !== 'agents')}
          onClick={() => save({ reset: true }, 'Panel looks reset to the defaults')}>Reset looks</Button>}
      >
        {off
          ? <p className="banner warn">{data.reason}</p>
          : <div className="row wrap"><Badge tone="good">Connected</Badge><span className="muted">Controlling <code>{data.widget}</code>{data.desktops ? '' : ' — no desktop session is logged in right now'}</span></div>}
      </Card>

      <Card title="Preview" subtitle="Roughly how a usage line will look. The real panel is drawn in your Omarchy theme's colors.">{preview}</Card>

      {GROUPS.map((g) => (
        <Card key={g.id} title={g.title} subtitle={g.subtitle}>
          {data.options.filter((o) => o.group === g.id).map((o) => (
            <div className="setting-row" key={o.key} id={`agents-${o.key}`}>
              <div className="setting-text"><label>{o.label}</label><p className="muted">{o.help}</p></div>
              <div className="setting-control">{control(o)}</div>
            </div>
          ))}
        </Card>
      ))}

      <Card title="Agents shown" subtitle="Hide agents you don't want listed in the panel. An agent that isn't signed in is hidden anyway.">
        <div className="row wrap" style={{ gap: 18 }}>
          {data.providers.map((p) => (
            <div key={p.id} className="row" style={{ gap: 8 }}>
              <Toggle checked={p.enabled} disabled={off} label={p.name}
                onChange={(v) => save({ providers: { [p.id]: v } }, `${p.name}: ${v ? 'shown' : 'hidden'}`)} />
              <span>{p.name}</span>
            </div>
          ))}
        </div>
      </Card>
    </div>
  )
}
