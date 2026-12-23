import { Button, Card, IconButton, Input } from '../../shared/components'
import { ICONS } from './icons'
import type { DockerNetwork } from './types'

export function NetworksTab({ items, busy, newName, setNewName, onCreate, onRemove }: {
  items: DockerNetwork[]; busy: string | null; newName: string; setNewName: (name: string) => void
  onCreate: () => void; onRemove: (n: DockerNetwork) => void
}) {
  return (
    <Card title="Networks" subtitle={`${items.length} network(s)`}>
      <div className="form-row">
        <Input value={newName} onChange={e => setNewName(e.target.value)} placeholder="New network name" style={{ maxWidth: 300 }} />
        <Button kind="primary" onClick={onCreate} disabled={busy === 'create-net' || !newName.trim()}>{busy === 'create-net' ? 'Creating…' : 'Create network'}</Button>
      </div>
      <div className="table-wrap">
        <table className="data-table">
          <thead><tr><th>Name</th><th>ID</th><th>Driver</th><th>Scope</th><th className="right">Containers</th><th className="right">Actions</th></tr></thead>
          <tbody>
            {items.map(n => (
              <tr key={n.id}>
                <td><b>{n.name}</b></td><td className="mono">{n.id}</td><td className="mono">{n.driver}</td><td className="mono">{n.scope}</td>
                <td className="mono right">{n.containers.length}</td>
                <td className="right">{['bridge', 'host', 'none'].includes(n.name) ? <span className="muted small">built-in</span> :
                  <IconButton kind="danger" label="Remove network" icon={ICONS.trash} onClick={() => onRemove(n)} disabled={busy === n.id} />}</td>
              </tr>
            ))}
            {items.length === 0 && <tr><td colSpan={6} className="empty">No networks</td></tr>}
          </tbody>
        </table>
      </div>
    </Card>
  )
}
