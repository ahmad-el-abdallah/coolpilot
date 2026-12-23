import { useState, type ReactNode } from 'react'
import { api } from '../../shared/api/client'
import { summarizeResults } from '../../shared/applyResults'
import { fmt, tempTone } from '../../shared/format'
import { usePoll, useSensorHistory, useSettings, useToast } from '../../shared/hooks'
import { Badge, Button, Card, Segmented, Stat, Toggle } from '../../shared/components'
import { FanCurveEditor } from './FanCurveEditor'
import { INFO, PRESETS, SECTION_TITLES } from './stabilityContent'
import { formatValue, StabilityItemRow } from './StabilityItemRow'
import type { StabilityItem, StabilityResult, StabilityState } from './types'

type Mode = 'default' | 'stability' | 'mixed' | 'unsupported'

/** Two big choices at the top of a section: factory Default or Stability. */
function SectionModes({ mode, on, busy, factory, stable, onPick }: {
  mode: Mode; on: boolean; busy: boolean; factory: string; stable: string
  onPick: (m: 'default' | 'stability') => void
}) {
  const tiles = [
    { id: 'default' as const, icon: '🏭', title: 'Default', text: 'Factory settings, like the first boot', values: factory },
    { id: 'stability' as const, icon: '🛡', title: 'Stability', text: on ? 'Protective settings, active now' : 'Protective settings, applied when Stability mode is on', values: stable },
  ]
  return (
    <div className="section-modes">
      {tiles.map((t) => {
        const active = mode === t.id
        return (
          <button key={t.id} type="button" disabled={busy} className={`section-mode ${active ? 'active' : ''}`}
            onClick={() => !active && onPick(t.id)}>
            <span className="mode-head">
              <span className="mode-icon small">{t.icon}</span><b>{t.title}</b>
              {active && <Badge tone="good">● selected</Badge>}
            </span>
            <small>{t.text}</small>
            <small className="values">{t.values}</small>
          </button>
        )
      })}
      {mode === 'mixed' && <p className="muted small mixed-note">Mixed — some items below are in Stability mode and some aren't.</p>}
    </div>
  )
}

export function StabilityPage() {
  const { data: st, setData, refresh } = usePoll<StabilityState>('/stability', 5000)
  const { now } = useSensorHistory(2)
  const { refresh: refreshSettings } = useSettings()
  const toast = useToast()
  const [busy, setBusy] = useState(false)

  const labels = Object.fromEntries(Object.entries(INFO).map(([k, v]) => [k, v.title]))
  /** `only`: the settings this action is about - notes about anything else are left out. */
  const run = async (fn: () => Promise<StabilityResult | StabilityState>, done: string, only?: string[]) => {
    setBusy(true)
    try {
      const r = await fn()
      if ('state' in r) {
        setData(r.state)
        const { failed, notes } = summarizeResults(r.results, { only, labels })
        if (failed.length) toast('error', `Some settings failed: ${failed.join('; ')}`)
        else toast('ok', notes.length ? `${done} (${notes.join('; ')})` : done)
      } else {
        setData(r)
        toast('ok', done)
      }
      refreshSettings()
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
    } finally {
      setBusy(false)
    }
  }
  const patch = (key: string, p: { enabled?: boolean; value?: unknown }) =>
    run(() => api.post<StabilityResult>('/stability/config', { items: { [key]: p } }),
      st?.on ? 'Saved and applied' : 'Saved — applies when Stability mode is on', [key])

  if (!st) return <div className="page"><Card><p className="muted">Loading…</p></Card></div>

  const differs = st.on && (st.items.some((i) => i.status === 'different') || st.fans.status === 'different')
  const level = st.total_count ? st.enabled_count / st.total_count : 0
  const pickSection = (id: string, title: string, mode: 'default' | 'stability') =>
    run(() => api.post<StabilityResult>('/stability/section', { section: id, mode }),
      mode === 'default' ? `${title}: factory settings restored` : `${title}: ${st.on ? 'Stability settings applied' : 'part of Stability mode'}`,
      st.sections.find((x) => x.id === id)?.keys ?? [])

  const section = (sec: StabilityState['sections'][number]): ReactNode => {
    const items = st.items.filter((i) => sec.keys.includes(i.key))
    const avail = items.filter((i) => i.setting.available)
    if (!avail.length) return null
    const title = SECTION_TITLES[sec.id] ?? sec.id
    const summary = (pick: (i: StabilityItem) => unknown) =>
      avail.map((i) => `${INFO[i.key].short} ${formatValue(i, pick(i))}`).join(' · ')
    return (
      <Card key={sec.id} title={title}>
        <SectionModes
          mode={sec.mode as Mode} on={st.on} busy={busy}
          factory={summary((i) => i.setting.default)} stable={summary((i) => i.value)}
          onPick={(m) => pickSection(sec.id, title, m)}
        />
        {items.map((i) => (
          <StabilityItemRow key={i.key} item={i} on={st.on} busy={busy} onPatch={(p) => patch(i.key, p)}
            onReset={() => run(() => api.post<StabilityResult>('/stability/reset', { key: i.key }), `${INFO[i.key].title} reset`, [i.key])} />
        ))}
      </Card>
    )
  }

  return (
    <div className="page">
      <Card className={`hero stab-hero ${st.on ? 'on' : ''}`}>
        <div className="hero-body">
          <div>
            <h2>
              🛡 Stability mode {st.on ? <Badge tone="good">ON</Badge> : <Badge>OFF</Badge>}
              <Badge tone="info">{st.power_source}</Badge>
            </h2>
            <p className="muted">
              Less heat and less current means less flexing of the board and its solder joints — it helps
              laptops that freeze or reset under load. Choose below exactly which protections you want.
            </p>
            <div className="meter" title={`${st.enabled_count} of ${st.total_count} protections included`}>
              <span style={{ width: `${level * 100}%` }} />
            </div>
            <small className="muted">{st.enabled_count} of {st.total_count} protections included</small>
          </div>
          <div className="stab-hero-side">
            <Button kind={st.on ? 'default' : 'primary'} disabled={busy}
              onClick={() => run(() => api.post<StabilityResult>('/stability', { enabled: !st.on }),
                st.on ? 'Stability mode off — previous values restored' : 'Stability mode on')}>
              {busy ? 'Applying…' : st.on ? 'Turn off' : 'Turn on'}
            </Button>
            <label className="inline small" title="Re-apply Stability mode every time the laptop starts">
              <Toggle checked={st.boot} disabled={busy}
                onChange={(v) => run(() => api.post<StabilityState>('/stability/boot', { enabled: v }),
                  v ? 'Stability mode will turn on at every boot' : 'Not applied at boot')} />
              Turn on at every boot
            </label>
          </div>
        </div>
        <div className="stats">
          <Stat label="CPU" value={fmt.temp(now?.cpu.temp)} tone={tempTone(now?.cpu.temp)} sub={`${fmt.ghz(now?.cpu.mhz)} avg`} />
          <Stat label="GPU" value={now?.gpu.state === 'suspended' ? 'asleep' : fmt.temp(now?.gpu.temp)} tone={tempTone(now?.gpu.temp)} />
          <Stat label="Battery draw" value={fmt.w(now?.battery.watts)} sub={now?.battery.ac ? 'on charger' : 'on battery'} />
          <Stat label="Fans" value={now?.fans.map((f) => f ?? '—').join(' / ') ?? '—'} sub="rpm" />
        </div>
        {differs && (
          <p className="banner warn row">
            Some values were changed since Stability mode was applied.
            <span className="spacer" />
            <Button disabled={busy} onClick={() => run(() => api.post<StabilityResult>('/stability', { enabled: true }), 'Re-applied')}>Re-apply</Button>
          </p>
        )}
      </Card>

      <Card title="Quick setups" subtitle="Start from a preset, then fine-tune any item below.">
        <div className="preset-grid">
          {PRESETS.map((p) => (
            <button key={p.id} type="button" className="test-tile" disabled={busy}
              onClick={() => run(
                () => p.items ? api.post<StabilityResult>('/stability/config', { items: p.items, fans: p.fans })
                  : api.post<StabilityResult>('/stability/reset', {}),
                `${p.title} setup ${st.on ? 'applied' : 'saved'}`)}>
              <b>{p.title}</b><small>{p.text}</small>
            </button>
          ))}
        </div>
      </Card>

      {st.sections.map(section)}

      {st.fans.available && (
        <Card
          title={<>Fans {st.on && st.fans.enabled && st.fans.status && (
            st.fans.status === 'applied' ? <Badge tone="good">✓ applied</Badge> : <Badge tone="warn">changed since</Badge>)}</>}
        >
          <SectionModes
            mode={st.fans.enabled ? 'stability' : 'default'} on={st.on} busy={busy}
            factory="Factory automatic curves (also sets the Fans page to Default)"
            stable={`${st.fans.preset} curve — fans start early and ${st.fans.preset === 'stability' ? 'never fully stop' : 'follow this preset'}`}
            onPick={(m) => pickSection('fans', 'Fans', m)}
          />
          <div className={st.fans.enabled ? '' : 'excluded'}>
            <div className="row wrap">
              <span className="muted">Stability curve:</span>
              <Segmented value={st.fans.preset} options={Object.keys(st.fans.presets)} disabled={busy || !st.fans.enabled}
                onChange={(v) => run(() => api.post<StabilityResult>('/stability/config', { fans: { preset: v } }), `Fan curve: ${v}`, [])} />
              {st.fans.preset !== st.fans.recommended.preset && (
                <button type="button" className="link" onClick={() => run(() => api.post<StabilityResult>('/stability/reset', { key: 'fans' }), 'Fan option reset', [])}>reset</button>
              )}
            </div>
            <FanCurveEditor points={st.fans.presets[st.fans.preset]} onChange={() => {}} currentTemp={now?.cpu.temp} disabled />
            <p className="muted">
              <span className="plus">＋</span> Cooler, steadier chips under load. <span className="minus">－</span> Louder.
              Fine-tune curves on the Fans page (Stability mode's curve wins while it's on).
            </p>
          </div>
        </Card>
      )}

      <Card title="Good to know">
        <ul className="plain-list">
          <li>Stability mode is a <b>workaround</b>, not a fix — moving or pressing the laptop can still freeze it.</li>
          <li>Changes on this page apply <b>immediately</b> while it's on. Switching a single item off restores that item's value from before Stability mode.</li>
          <li><b>Default</b> on a section puts that section's factory (first-boot) values back right away and leaves it out of Stability mode. <b>Stability</b> puts it back in.</li>
          <li>It re-applies automatically after sleep and when you plug in or unplug the charger (the firmware changes its limits then).</li>
          <li>Need full power for a game or a big job? Turn it off, keep the laptop still on a desk, and turn it back on afterwards.</li>
          <li>
            <Button kind="ghost" disabled={busy} onClick={() => run(() => api.post<StabilityResult>('/stability/reset', {}), 'Everything reset to recommended')}>
              Reset everything to recommended
            </Button>
          </li>
        </ul>
      </Card>
    </div>
  )
}
