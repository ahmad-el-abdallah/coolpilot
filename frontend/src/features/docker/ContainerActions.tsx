import { IconButton } from '../../shared/components'
import { ICONS } from './icons'
import type { ContainerRef } from './types'

export function ContainerActions({ c, busy, onAction }: { c: ContainerRef & { status: string }; busy: boolean; onAction: (a: string, c: ContainerRef) => void }) {
  return (
    <div className="action-group">
      {(c.status === 'running' || c.status === 'restarting') && <>
        {c.status === 'running' && <IconButton label="Pause" icon={ICONS.pause} onClick={() => onAction('pause', c)} disabled={busy} />}
        <IconButton label="Restart" icon={ICONS.restart} onClick={() => onAction('restart', c)} disabled={busy} />
        <IconButton label="Stop" icon={ICONS.stop} onClick={() => onAction('stop', c)} disabled={busy} />
      </>}
      {c.status === 'paused' && <IconButton kind="primary" label="Resume" icon={ICONS.play} onClick={() => onAction('unpause', c)} disabled={busy} />}
      {!['running', 'restarting', 'paused'].includes(c.status) && <IconButton kind="primary" label="Start" icon={ICONS.play} onClick={() => onAction('start', c)} disabled={busy} />}
      <IconButton kind="danger" label="Remove" icon={ICONS.trash} onClick={() => onAction('remove', c)} disabled={busy} />
    </div>
  )
}
