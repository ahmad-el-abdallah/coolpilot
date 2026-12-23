import { useState } from 'react'
import { api } from '../../shared/api/client'
import { usePoll, useToast } from '../../shared/hooks'
import { Badge, Button, Card, Segmented, Slider } from '../../shared/components'
import type { NightLightMode, NightLightResult, NightLightState } from './types'

const MARKS = [6500, 5000, 4000, 3000, 2000]
const fmt = (v: number) => `${v}K`

type Draft = {
  mode: NightLightMode
  permanent_temp: number
  day_temp: number; day_time: string
  night_temp: number; night_time: string
}

function draftFrom(s: NightLightState): Draft {
  return {
    mode: s.mode, permanent_temp: s.permanent_temp,
    day_temp: s.day_temp, day_time: s.day_time,
    night_temp: s.night_temp, night_time: s.night_time,
  }
}

/** Whether applying this draft would change hyprsunset.conf's content - any
 * such change forces a restart if the daemon is already running, since a
 * running daemon only ever re-reads the file at its own startup (not just on
 * a schedule change - even a plain permanent-temperature tweak leaves a stale
 * profile that would otherwise re-fire at the next midnight). */
function draftChanged(draft: Draft, saved: NightLightState): boolean {
  if (draft.mode !== saved.mode) return true
  if (draft.mode === 'permanent') return draft.permanent_temp !== saved.permanent_temp
  if (draft.mode === 'schedule') {
    return draft.day_temp !== saved.day_temp || draft.day_time !== saved.day_time ||
      draft.night_temp !== saved.night_temp || draft.night_time !== saved.night_time
  }
  return false
}

export function NightLightPage() {
  const { data, setData, refresh } = usePoll<NightLightState>('/nightlight', 15000)
  const toast = useToast()
  const [draft, setDraft] = useState<Draft | null>(null)

  if (!data) return <div className="page"><Card title="Night Light"><p className="muted">Loading…</p></Card></div>
  if (!data.available) {
    return <div className="page"><Card title="Night Light"><p className="muted">Not supported — this isn't a Hyprland session.</p></Card></div>
  }

  const d = draft ?? draftFrom(data)
  const dirty = !!draft
  const willRestart = data.daemon_running && d.mode !== 'off' && draftChanged(d, data)

  const apply = async () => {
    try {
      const r = await api.post<NightLightResult>('/nightlight', d)
      setData(r)
      setDraft(null)
      toast('ok', r.restarted ? 'Applied — hyprsunset restarted to pick up the change' : 'Applied')
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
    }
  }

  const reapply = async () => {
    try {
      const r = await api.post<NightLightResult>('/nightlight', { mode: data.mode })
      setData(r)
      toast('ok', 'Re-applied')
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
    }
  }

  const needsDaemon = data.mode !== 'off' && !data.daemon_running
  const status = needsDaemon
    ? <Badge tone="bad">hyprsunset isn't running</Badge>
    : data.mode !== 'off' && data.daemon_running
      ? <Badge tone="good">Currently {data.live_temp}K</Badge>
      : <Badge tone="info">Off</Badge>

  return (
    <div className="page">
      <Card
        title="Night Light"
        subtitle="A blue-light filter via Hyprland's own hyprsunset daemon."
        actions={<div className="row">{status}{needsDaemon && <Button kind="ghost" onClick={reapply}>Re-apply</Button>}</div>}
      >
        <div className="setting-row">
          <div className="setting-text"><label>Mode</label></div>
          <div className="setting-control">
            <Segmented<NightLightMode>
              value={d.mode} options={['off', 'permanent', 'schedule']}
              labels={{ off: 'Off', permanent: 'Permanent', schedule: 'Schedule' }}
              onChange={(mode) => setDraft({ ...d, mode })}
            />
          </div>
        </div>

        {d.mode === 'permanent' && (
          <div className="setting-row">
            <div className="setting-text"><label>Temperature</label></div>
            <div className="setting-control">
              <Slider value={d.permanent_temp} min={1000} max={6500} step={100} marks={MARKS} format={fmt}
                onCommit={(permanent_temp) => setDraft({ ...d, permanent_temp })} />
            </div>
          </div>
        )}

        {d.mode === 'schedule' && (
          <>
            <div className="setting-row">
              <div className="setting-text"><label>Day temperature</label></div>
              <div className="setting-control">
                <Slider value={d.day_temp} min={1000} max={6500} step={100} marks={MARKS} format={fmt}
                  onCommit={(day_temp) => setDraft({ ...d, day_temp })} />
              </div>
            </div>
            <div className="setting-row">
              <div className="setting-text"><label>Day starts at</label></div>
              <div className="setting-control">
                <input type="time" value={d.day_time} onChange={(e) => setDraft({ ...d, day_time: e.target.value })} />
              </div>
            </div>
            <div className="setting-row">
              <div className="setting-text"><label>Night temperature</label></div>
              <div className="setting-control">
                <Slider value={d.night_temp} min={1000} max={6500} step={100} marks={MARKS} format={fmt}
                  onCommit={(night_temp) => setDraft({ ...d, night_temp })} />
              </div>
            </div>
            <div className="setting-row">
              <div className="setting-text"><label>Night starts at</label></div>
              <div className="setting-control">
                <input type="time" value={d.night_time} onChange={(e) => setDraft({ ...d, night_time: e.target.value })} />
              </div>
            </div>
          </>
        )}

        {willRestart && (
          <p className="muted small">
            Applying this briefly restarts hyprsunset — you may see a short flash back to normal colors while it reloads.
          </p>
        )}

        <div className="row wrap">
          <span className="spacer" />
          {dirty && <Button kind="ghost" onClick={() => setDraft(null)}>Reset</Button>}
          <Button kind="primary" disabled={!dirty} onClick={apply}>Apply</Button>
        </div>
      </Card>
    </div>
  )
}
