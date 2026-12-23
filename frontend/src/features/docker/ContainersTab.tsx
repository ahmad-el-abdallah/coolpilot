import { Badge, Card, Segmented, Toggle } from '../../shared/components'
import { AppGroup } from './AppGroup'
import { ContainerActions } from './ContainerActions'
import type { ContainerApp } from './containerApps'
import { STATUS_COLOR } from './containerStatus'
import { ICONS } from './icons'
import type { ContainerRef, DockerContainer } from './types'
import type { ContainerList } from './useContainerList'

/** Every container, grouped by Compose app or as one sortable table. */
export function ContainersTab({ containersData, list, busy, openDetail, handleAction, setAutostart, groupAction }: {
  containersData: DockerContainer[] | null; list: ContainerList; busy: string | null
  openDetail: (c: DockerContainer) => void; handleAction: (action: string, c: ContainerRef) => void
  setAutostart: (c: ContainerRef, on: boolean) => void; groupAction: (app: ContainerApp, action: 'start' | 'stop' | 'restart') => void
}) {
  const { filter, setFilter, sortKey, sortDesc, sortBy, view, setView, collapsed, toggleGroup, sorted, apps } = list
  const th = (key: keyof DockerContainer, label: string) => (
    <th className="sortable" onClick={() => sortBy(key)}>
      {label}{sortKey === key && <span className="sort-ind">{sortDesc ? ICONS.down : ICONS.up}</span>}
    </th>
  )
  return (
    <Card title="Containers" subtitle={`${apps.length} app(s) · ${containersData?.length ?? 0} container(s) · ${(containersData ?? []).filter(c => c.status === 'running').length} running`}
      actions={<>
        <Segmented value={view} options={['apps', 'all'] as const} labels={{ apps: 'By app', all: 'All' }} onChange={setView} />
        <input type="search" className="filter" placeholder="Filter app, service, image, status…" value={filter} onChange={e => setFilter(e.target.value)} />
      </>}>
      {view === 'apps' ? (
        <div className="app-list">
          {apps.map(app => (
            <AppGroup key={app.key} app={app} open={!!filter || !collapsed[app.key]} busy={busy} onToggle={() => toggleGroup(app.key)}
              onOpen={openDetail} onAction={handleAction} onAutostart={setAutostart} onGroupAction={groupAction} />
          ))}
          {apps.length === 0 && <p className="empty">{filter ? 'No containers match the filter' : 'No containers yet'}</p>}
        </div>
      ) : (
      <div className="table-wrap">
        <table className="data-table">
          <thead>
            <tr>
              {th('name', 'Name')}{th('image', 'Image')}{th('status', 'Status')}{th('ports', 'Ports')}{th('created', 'Created')}
              <th title="Restart this container automatically when Docker starts (e.g. at boot)">Auto-start</th>
              <th className="right">Actions</th>
            </tr>
          </thead>
          <tbody>
            {sorted.map(c => {
              const b = busy === c.id
              return (
                <tr key={c.id} onClick={() => openDetail(c)} className="clickable">
                  <td><b>{c.name}</b></td>
                  <td className="mono ellipsis">{c.image}</td>
                  <td><Badge tone={STATUS_COLOR[c.status] ?? 'info'}>{c.status}</Badge></td>
                  <td className="mono ellipsis">{c.ports.join(', ') || '—'}</td>
                  <td className="mono">{c.created}</td>
                  <td onClick={e => e.stopPropagation()}>
                    <Toggle checked={c.restart_policy !== 'no'} disabled={b} label={`Auto-start ${c.name}`} onChange={v => setAutostart(c, v)} />
                  </td>
                  <td onClick={e => e.stopPropagation()}>
                    <ContainerActions c={c} busy={b} onAction={handleAction} />
                  </td>
                </tr>
              )
            })}
            {sorted.length === 0 && <tr><td colSpan={7} className="empty">{filter ? 'No containers match the filter' : 'No containers yet'}</td></tr>}
          </tbody>
        </table>
      </div>
      )}
    </Card>
  )
}
