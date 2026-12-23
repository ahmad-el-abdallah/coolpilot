import { PERFORMANCE_MODE_LABELS } from '../../shared/format'
import { Badge, Segmented, Slider, Toggle } from '../../shared/components'
import { INFO, MIN, POWER_DEPENDENT } from './stabilityContent'
import type { StabilityItem } from './types'

/** A setting's value the way the page writes it. */
export function formatValue(item: StabilityItem, v: unknown): string {
  const s = item.setting
  if (v === MIN) return item.target != null ? `lowest allowed (${formatValue(item, item.target)})` : 'lowest allowed'
  if (typeof v === 'boolean') return v ? 'on' : 'off'
  if (s.unit === 'MHz') return `${(Number(v) / 1000).toFixed(2)} GHz`
  if (typeof v === 'number') return `${v}${s.unit ? ' ' + s.unit : ''}`
  return PERFORMANCE_MODE_LABELS[String(v)] ?? String(v).replace(/_/g, ' ')
}

function StatusBadge({ item, on }: { item: StabilityItem; on: boolean }) {
  if (!on || !item.status) return null
  switch (item.status) {
    case 'applied': return <Badge tone="good">✓ applied</Badge>
    case 'different': return <Badge tone="warn">changed since — now {formatValue(item, item.setting.value)}</Badge>
    case 'firmware': return <Badge tone="info">🔒 {item.skip}</Badge>
    case 'off': return <Badge>not managed</Badge>
    default: return null
  }
}

function ValueEditor({ item, disabled, onValue }: { item: StabilityItem; disabled: boolean; onValue: (v: unknown) => void }) {
  const s = item.setting
  if (!s.available) return <span className="muted">Not supported on this laptop</span>
  if (s.kind === 'choice') {
    return <Segmented value={item.value as string} options={s.choices ?? []} disabled={disabled}
      labels={item.key === 'platform_profile' ? PERFORMANCE_MODE_LABELS : undefined} onChange={onValue} />
  }
  if (s.kind === 'bool') {
    // for boost the protective value is "off"
    return <Segmented value={item.value ? 'on' : 'off'} options={['off', 'on']} disabled={disabled}
      labels={{ off: 'Off', on: 'On' }} onChange={(v) => onValue(v === 'on')} />
  }
  const lo = s.min ?? 0
  const hi = s.max ?? 100
  const isMin = item.value === MIN
  const format = s.unit === 'MHz' ? (v: number) => `${(v / 1000).toFixed(2)} GHz` : (v: number) => `${v}${s.unit ? ' ' + s.unit : ''}`
  const marks = item.key === 'cpu_max_mhz' ? [2000, 2500, 3000, 3500].filter((m) => m >= lo && m <= hi)
    : item.key === 'charge_limit' ? [60, 80, 100] : undefined
  return (
    <div className="stab-editor">
      {POWER_DEPENDENT.has(item.key) && (
        <label className="inline small">
          <Toggle checked={isMin} disabled={disabled || s.locked} label="Lowest allowed"
            onChange={(v) => onValue(v ? MIN : (typeof item.target === 'number' ? item.target : lo))} />
          Lowest allowed{isMin && item.target != null ? ` (${format(Number(item.target))} now)` : ''}
        </label>
      )}
      {s.locked ? (
        <span className="muted">🔒 Fixed at {format(Number(s.value))} by firmware right now</span>
      ) : !isMin && (
        <Slider value={Math.min(Math.max(Number(item.value), lo), hi)} min={lo} max={hi}
          step={s.unit === 'MHz' ? 100 : 1} format={format} marks={marks} disabled={disabled} onCommit={onValue} />
      )}
    </div>
  )
}

export function StabilityItemRow({ item, on, busy, onPatch, onReset }: {
  item: StabilityItem; on: boolean; busy: boolean
  onPatch: (p: { enabled?: boolean; value?: unknown }) => void; onReset: () => void
}) {
  const info = INFO[item.key]
  const off = !item.enabled
  return (
    <div className={`stab-row ${off ? 'excluded' : ''}`} id={`stab-${item.key}`}>
      <div className="stab-switch">
        <Toggle checked={item.enabled} disabled={busy || !item.setting.available} label={`Include ${info.title}`}
          onChange={(v) => onPatch({ enabled: v })} />
      </div>
      <div className="stab-text">
        <div className="stab-title">
          <b>{info.title}</b> <StatusBadge item={item} on={on} />
          {item.note && on && item.enabled && <Badge tone="info">{item.note}</Badge>}
        </div>
        <p><span className="plus">＋</span> {info.helps}</p>
        <p><span className="minus">－</span> {info.costs}</p>
        <div className="stab-meta">
          {item.setting.default !== undefined && <>Factory: <b>{formatValue(item, item.setting.default)}</b>{' · '}</>}
          Recommended: <b>{formatValue(item, item.recommended)}</b>
          {item.customized && <button type="button" className="link" disabled={busy} onClick={onReset}>reset</button>}
          {on && item.restore != null && <span className="muted"> · turning Stability off restores {formatValue(item, item.restore)}</span>}
        </div>
      </div>
      <div className="stab-control">
        <ValueEditor item={item} disabled={busy || off} onValue={(v) => onPatch({ value: v })} />
      </div>
    </div>
  )
}
