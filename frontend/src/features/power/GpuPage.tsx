import { useState } from 'react'
import { api } from '../../shared/api/client'
import { fmt, tempTone } from '../../shared/format'
import { usePoll, useSensorHistory, useToast } from '../../shared/hooks'
import { Badge, Button, Card, Modal, Segmented, SettingControl, Stat } from '../../shared/components'
import type { DesktopGpuMode, DesktopGpuState } from './types'

const MODES: DesktopGpuMode[] = ['dgpu', 'igpu']

function DesktopGpuCard() {
  const { data: dm, setData, refresh } = usePoll<DesktopGpuState>('/gpu/desktop-mode', 10000)
  const toast = useToast()
  const [busy, setBusy] = useState(false)
  const [confirmRestart, setConfirmRestart] = useState(false)

  if (!dm) {
    return <Card title="Desktop GPU"><p className="muted">Checking GPUs…</p></Card>
  }

  if (!dm.available) {
    return (
      <Card title="Desktop GPU">
        <p className="muted">
          Desktop GPU switching requires both an integrated GPU and an NVIDIA GPU in an active desktop session.
        </p>
      </Card>
    )
  }

  const igpuName = dm.igpu?.name ?? 'Integrated GPU'
  const dgpuName = dm.dgpu?.name ?? 'NVIDIA dGPU'
  const labels: Record<DesktopGpuMode, string> = {
    dgpu: `${dgpuName} (Direct)`,
    igpu: `${igpuName} (Save VRAM)`,
  }

  const choose = async (mode: DesktopGpuMode) => {
    if (busy || mode === dm.configured) return
    setBusy(true)
    try {
      const next = await api.post<DesktopGpuState>('/gpu/desktop-mode', { mode })
      setData(next)
      toast('ok', next.restart_required
        ? `Saved ${labels[mode]} — log out and back in to apply`
        : `Desktop GPU set to ${labels[mode]}`)
    } catch (e) {
      toast('error', (e as Error).message)
      void refresh()
    } finally {
      setBusy(false)
    }
  }

  const restartSession = async () => {
    setConfirmRestart(false)
    setBusy(true)
    try {
      await api.post('/gpu/desktop-mode/restart', {})
      toast('ok', 'Restarting Hyprland session…')
    } catch (e) {
      toast('error', (e as Error).message)
      setBusy(false)
    }
  }

  return (
    <Card
      title={<>Desktop GPU {dm.restart_required && <Badge tone="warn">restart session to apply</Badge>}</>}
      subtitle="Choose which GPU renders Hyprland and desktop apps. Takes effect on your next login."
    >
      <div className="row wrap" style={{ marginBottom: 12 }}>
        {dm.active && (
          <Badge tone={dm.active === dm.configured ? 'good' : 'warn'}>
            Running now: {dm.active === 'igpu' ? igpuName : dgpuName}
          </Badge>
        )}
        <Badge tone="info">Saved: {dm.configured === 'igpu' ? igpuName : dgpuName}</Badge>
        {dm.display_owner && (
          <Badge tone="info">
            Screen wired to: {dm.display_owner === 'igpu' ? igpuName : dgpuName}
          </Badge>
        )}
      </div>

      <div className="setting-row">
        <div className="setting-text">
          <label>Hyprland & desktop rendering</label>
          <p className="muted">
            Switch to {igpuName} to keep RTX VRAM free for Omo Agent and CUDA, or keep {dgpuName} for direct gaming output.
          </p>
        </div>
        <div>
          <Segmented value={dm.configured} options={MODES} labels={labels} onChange={choose} disabled={busy} />
        </div>
      </div>

      <table className="table" style={{ marginBottom: 12 }}>
        <thead><tr><th>Mode</th><th>Pros</th><th>Trade-offs</th></tr></thead>
        <tbody>
          <tr style={dm.configured === 'dgpu' ? { fontWeight: 600 } : undefined}>
            <td>{labels.dgpu}</td>
            <td>Best gaming latency/VRR, keeps full system RAM free</td>
            <td>Desktop apps use ~400–540 MB of RTX VRAM</td>
          </tr>
          <tr style={dm.configured === 'igpu' ? { fontWeight: 600 } : undefined}>
            <td>{labels.igpu}</td>
            <td>Frees ~400–540 MB of RTX VRAM for Omo Agent / CUDA, smoother UI during inference</td>
            <td>Uses ~300–500 MB system RAM; launch games with <span className="mono">prime-run</span></td>
          </tr>
        </tbody>
      </table>

      {dm.configured === 'igpu' && dm.display_owner === 'dgpu' && (
        <p className="banner info" style={{ marginBottom: dm.restart_required ? 12 : 0 }}>
          Your laptop panel is currently wired to the NVIDIA GPU in BIOS (Direct MUX). Switching to {igpuName} still
          moves desktop app rendering off the RTX VRAM, but switch BIOS graphics to Hybrid mode if you also want the
          NVIDIA GPU to sleep at 0 W.
        </p>
      )}

      {dm.restart_required && (
        <div className="banner warn row wrap" style={{ justifyContent: 'space-between', alignItems: 'center' }}>
          <span>Log out and back in (or restart Hyprland) to switch from {dm.active === 'igpu' ? igpuName : dgpuName} to {dm.configured === 'igpu' ? igpuName : dgpuName}.</span>
          <Button size="sm" kind="primary" disabled={busy} onClick={() => setConfirmRestart(true)}>
            Restart Hyprland now
          </Button>
        </div>
      )}

      {confirmRestart && (
        <Modal
          title="Restart Hyprland session?"
          onClose={() => setConfirmRestart(false)}
          actions={<>
            <Button onClick={() => setConfirmRestart(false)}>Cancel</Button>
            <Button kind="danger" onClick={restartSession}>Restart session</Button>
          </>}
        >
          <p>
            This closes all open windows and restarts your Hyprland session so{' '}
            <b>{dm.configured === 'igpu' ? igpuName : dgpuName}</b> becomes active. Save any unsaved work first.
          </p>
        </Modal>
      )}
    </Card>
  )
}

export function GpuPage() {
  const { now } = useSensorHistory(2)
  const g = now?.gpu
  return (
    <div className="page">
      <Card title={g?.name ?? 'NVIDIA GPU'} subtitle={g?.driver ? `Driver ${g.driver} · ${g.state}` : g?.state ?? ''}>
        {g?.state === 'suspended' ? (
          <p className="muted">💤 The GPU is asleep. It wakes automatically when a game or app needs it.</p>
        ) : (
          <div className="stats">
            <Stat label="Temp" value={fmt.temp(g?.temp)} tone={tempTone(g?.temp)} />
            <Stat label="Power" value={fmt.w(g?.watts)} />
            <Stat label="Clock" value={g?.mhz != null ? `${g.mhz} MHz` : '—'} />
            <Stat label="Usage" value={fmt.pct(g?.usage)} />
            <Stat label="VRAM" value={g?.vram_used != null ? `${Math.round(g.vram_used)} / ${Math.round(g.vram_total ?? 0)} MB` : '—'} />
          </div>
        )}
      </Card>
      <Card title="GPU power & heat">
        <SettingControl k="gpu_dynamic_boost" />
        <SettingControl k="gpu_temp_target" />
      </Card>
      <DesktopGpuCard />
    </div>
  )
}
