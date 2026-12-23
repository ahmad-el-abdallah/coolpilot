import { fmt } from '../../shared/format'
import { Button, Card, IconButton, Input } from '../../shared/components'
import { ICONS } from './icons'
import type { DockerVolume } from './types'

export function VolumesTab({ items, busy, newName, setNewName, onCreate, onRemove }: {
  items: DockerVolume[]; busy: string | null; newName: string; setNewName: (name: string) => void
  onCreate: () => void; onRemove: (name: string) => void
}) {
  return (
    <Card title="Volumes" subtitle={`${items.length} volume(s)`}>
      <div className="form-row">
        <Input value={newName} onChange={e => setNewName(e.target.value)} placeholder="New volume name" style={{ maxWidth: 300 }} />
        <Button kind="primary" onClick={onCreate} disabled={busy === 'create-vol' || !newName.trim()}>{busy === 'create-vol' ? 'Creating…' : 'Create volume'}</Button>
      </div>
      <div className="table-wrap">
        <table className="data-table">
          <thead><tr><th>Name</th><th>Driver</th><th>Mountpoint</th><th className="right">Size</th><th className="right">Actions</th></tr></thead>
          <tbody>
            {items.map(v => (
              <tr key={v.name}>
                <td><b>{v.name.length > 24 ? v.name.slice(0, 12) + '…' : v.name}</b></td><td className="mono">{v.driver}</td>
                <td className="mono ellipsis">{v.mountpoint}</td><td className="mono right">{v.size_mb ? fmt.mem(v.size_mb) : '—'}</td>
                <td className="right"><IconButton kind="danger" label="Remove volume" icon={ICONS.trash} onClick={() => onRemove(v.name)} disabled={busy === v.name} /></td>
              </tr>
            ))}
            {items.length === 0 && <tr><td colSpan={5} className="empty">No volumes</td></tr>}
          </tbody>
        </table>
      </div>
    </Card>
  )
}
