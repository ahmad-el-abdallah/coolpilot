import { Badge, IconButton, Toggle } from '../../shared/components'
import { ContainerActions } from './ContainerActions'
import type { ContainerApp } from './containerApps'
import { STATUS_COLOR } from './containerStatus'
import { ICONS } from './icons'
import type { ContainerRef, DockerContainer } from './types'

/** One Compose app: its state, start/restart/stop for all of it, and its containers. */
export function AppGroup({ app, open, busy, onToggle, onOpen, onAction, onAutostart, onGroupAction }: {
  app: ContainerApp; open: boolean; busy: string | null; onToggle: () => void; onOpen: (c: DockerContainer) => void
  onAction: (a: string, c: ContainerRef) => void; onAutostart: (c: ContainerRef, on: boolean) => void; onGroupAction: (app: ContainerApp, a: 'start' | 'stop' | 'restart') => void
}) {
  const total = app.items.length
  const tone = app.running === total ? 'good' : app.running === 0 ? 'bad' : 'warn'
  const groupBusy = busy === `app:${app.key}`
  const canStart = app.items.some(c => !['running', 'paused', 'restarting'].includes(c.status))
  const canStop = app.running + app.restarting > 0
  return (
    <section className={`app-group ${open ? 'open' : ''}`}>
      <header className="app-head" onClick={onToggle} role="button" tabIndex={0} aria-expanded={open}
        onKeyDown={e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); onToggle() } }}>
        <span className="chev">{ICONS.chevron}</span>
        <span className={`dot ${tone}`} />
        <div className="app-title">
          <b>{app.name}</b>
          {app.dir && <span className="mono muted small ellipsis" title={app.dir}>{app.dir}</span>}
        </div>
        <Badge tone={tone}>{app.running}/{total} running</Badge>
        {app.restarting > 0 && <Badge tone="warn">{app.restarting} restarting</Badge>}
        <span className="spacer" />
        <div className="action-group" onClick={e => e.stopPropagation()}>
          <IconButton label={`Start all in ${app.name}`} icon={ICONS.play} kind="primary" onClick={() => onGroupAction(app, 'start')} disabled={!canStart || groupBusy} />
          <IconButton label={`Restart all in ${app.name}`} icon={ICONS.restart} onClick={() => onGroupAction(app, 'restart')} disabled={!canStop || groupBusy} />
          <IconButton label={`Stop all in ${app.name}`} icon={ICONS.stop} onClick={() => onGroupAction(app, 'stop')} disabled={!canStop || groupBusy} />
        </div>
      </header>
      {open && (
        <div className="table-wrap">
          <table className="data-table compact">
            <thead><tr><th>Service</th><th>Status</th><th>Image</th><th>Ports</th><th title="Restart this container automatically when Docker starts (e.g. at boot)">Auto-start</th><th className="right">Actions</th></tr></thead>
            <tbody>
              {app.items.map(c => {
                const b = busy === c.id || groupBusy
                return (
                  <tr key={c.id} className="clickable" onClick={() => onOpen(c)}>
                    <td>
                      <div className="svc"><b>{c.service || c.name}</b>{c.oneoff && <Badge tone="info">one-off</Badge>}</div>
                      {c.service && c.service !== c.name && <div className="mono muted small">{c.name}</div>}
                    </td>
                    <td><Badge tone={STATUS_COLOR[c.status] ?? 'info'}>{c.status}</Badge></td>
                    <td className="mono ellipsis">{c.image}</td>
                    <td className="mono ellipsis">{c.ports.join(', ') || '—'}</td>
                    <td onClick={e => e.stopPropagation()}><Toggle checked={c.restart_policy !== 'no'} disabled={b} label={`Auto-start ${c.name}`} onChange={v => onAutostart(c, v)} /></td>
                    <td onClick={e => e.stopPropagation()}><ContainerActions c={c} busy={b} onAction={onAction} /></td>
                  </tr>
                )
              })}
            </tbody>
          </table>
        </div>
      )}
    </section>
  )
}
