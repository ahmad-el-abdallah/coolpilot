import { fmt } from '../../shared/format'
import { Button, Card, IconButton, Input } from '../../shared/components'
import { ICONS } from './icons'
import type { DockerImage } from './types'

export function ImagesTab({ items, busy, newName, setNewName, onCreate, onRemove }: {
  items: DockerImage[]; busy: string | null; newName: string; setNewName: (name: string) => void
  onCreate: () => void; onRemove: (id: string) => void
}) {
  return (
    <Card title="Images" subtitle={`${items.length} image(s)`}>
      <div className="form-row">
        <Input value={newName} onChange={e => setNewName(e.target.value)} placeholder="Image to pull, e.g. nginx:alpine" style={{ flex: 1, maxWidth: 400 }} />
        <Button kind="primary" onClick={onCreate} disabled={busy === 'pull' || !newName.trim()}>{busy === 'pull' ? 'Pulling…' : 'Pull image'}</Button>
      </div>
      <div className="table-wrap">
        <table className="data-table">
          <thead><tr><th>Repository:Tag</th><th>ID</th><th className="right">Size</th><th>Created</th><th className="right">Actions</th></tr></thead>
          <tbody>
            {items.map((img, i) => (
              <tr key={img.id + i}>
                <td className="mono">{img.repo_tags.join(', ')}</td><td className="mono">{img.id}</td>
                <td className="mono right">{fmt.mem(img.size_mb)}</td><td className="mono">{img.created}</td>
                <td className="right"><IconButton kind="danger" label="Remove image" icon={ICONS.trash} onClick={() => onRemove(img.id)} disabled={busy === img.id} /></td>
              </tr>
            ))}
            {items.length === 0 && <tr><td colSpan={5} className="empty">No images</td></tr>}
          </tbody>
        </table>
      </div>
    </Card>
  )
}
