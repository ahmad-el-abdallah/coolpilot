import { api } from '../../shared/api/client'
import type { AlertsState } from '../../shared/api/types'
import { usePoll, useToast } from '../../shared/hooks'
import { Slider, Toggle } from '../../shared/components'

/** The "Battery low" desktop alert, editable from the Battery page. Same setting as on the Alerts page. */
export function LowBatteryAlert() {
  const { data, setData, refresh } = usePoll<AlertsState>('/alerts', 15000)
  const toast = useToast()
  const it = data?.items.find((i) => i.kind === 'battery_low')
  if (!data || !it || it.threshold === undefined) return null

  const save = async (patch: { enabled?: boolean; threshold?: number }, msg: string) => {
    try {
      setData(await api.post<AlertsState>('/alerts', { items: { battery_low: patch } }))
      toast('ok', msg)
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
    }
  }
  const off = !data.enabled || !it.enabled

  return (
    <div className="setting-row" id="battery-low">
      <div className="setting-text">
        <label>Low battery warning</label>
        <p className="muted">
          {data.enabled
            ? 'Pops up once when the battery drops to this level while unplugged.'
            : 'Desktop alerts are switched off — turn them on from the Alerts page.'}
        </p>
      </div>
      <div className="setting-control">
        <div style={{ flex: 1, maxWidth: 320 }}>
          <Slider value={it.threshold} min={it.min!} max={it.max!} marks={[10, 20, 30]} disabled={off}
            format={(v) => `${v}%`} onCommit={(v) => save({ threshold: v }, `Warn me when the battery drops to ${v}%`)} />
        </div>
        <Toggle checked={it.enabled} disabled={!data.enabled} label="Low battery warning"
          onChange={(v) => save({ enabled: v }, `Low battery warning ${v ? 'on' : 'off'}`)} />
      </div>
    </div>
  )
}
