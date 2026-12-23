import { Badge, Button, Toggle } from '../../shared/components'
import { ICONS } from './icons'
import type { DockerDaemon } from './types'

/** Start/Stop act now; "Start at boot" is a separate, persistent switch. */
export function DaemonControls({ daemon, busy, onAction }: {
  daemon: DockerDaemon | null; busy: string | null; onAction: (a: 'start' | 'stop' | 'enable' | 'disable') => void
}) {
  const running = daemon?.running ?? false
  const enabled = daemon?.enabled ?? false
  const loading = daemon === null
  const working = busy?.startsWith('daemon') ?? false
  return (
    <div className="daemon-panel">
      <div className="daemon-block">
        <span className="daemon-label">Now</span>
        <Badge tone={loading ? 'info' : running ? 'good' : 'bad'}>{loading ? '…' : running ? 'Running' : 'Stopped'}</Badge>
        <div className="btn-pair">
          <Button size="sm" kind="primary" icon={ICONS.play} onClick={() => onAction('start')} disabled={loading || running || working} title="Start Docker now">Start</Button>
          <Button size="sm" kind="ghost" icon={ICONS.stop} onClick={() => onAction('stop')} disabled={loading || !running || working} title="Stop Docker now">Stop</Button>
        </div>
      </div>
      <div className="daemon-block">
        <span className="daemon-label">On boot</span>
        <Toggle checked={enabled} disabled={loading || working} label="Start Docker at boot"
          onChange={v => onAction(v ? 'enable' : 'disable')} />
        <span className="muted small">{enabled ? 'Starts at boot' : 'Manual start'}</span>
      </div>
    </div>
  )
}
