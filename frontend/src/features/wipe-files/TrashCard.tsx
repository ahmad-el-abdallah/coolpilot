import { Button, Card } from '../../shared/components'
import type { WipeTrash } from './types'
import { size } from './wipeText'

/** What is still in the trash, and adding it to the list. */
export function TrashCard({ trash, error, listed, wiping, onRefresh, onAdd }: {
  trash: WipeTrash | null; error: string; listed: Set<string>; wiping: boolean
  onRefresh: () => void; onAdd: (items: { path: string }[]) => void
}) {
  const notListed = (trash?.items ?? []).filter((t) => !listed.has(t.path))
  return (
    <Card
      title="Trash"
      subtitle="Things you deleted that are still on the drive. Add them to the list to wipe them for good, together with the record of where they came from."
      actions={!wiping && (
        <>
          <Button onClick={onRefresh}>Refresh</Button>
          <Button disabled={notListed.length === 0} onClick={() => onAdd(notListed)}>Add all</Button>
        </>
      )}
    >
      {error && <p className="banner bad">{error}</p>}
      {!trash && <p className="muted">Looking in the trash…</p>}
      {trash && trash.items.length === 0 && !error && <p className="muted">Your trash is empty, on this computer's drives.</p>}
      {trash && trash.items.length > 0 && (
        <div className="wipe-trash">
          {trash.items.slice(0, 200).map((t) => (
            <div key={t.path} className="wipe-trash-row">
              <div className="wipe-name" title={t.path}>
                <b>{t.name}</b>
                <span className="muted">
                  {[t.origin ? `from ${t.origin}` : 'no record of where it came from', t.deleted ? t.deleted.replace('T', ' ') : '', t.type === 'folder' ? 'folder' : size(t.bytes), t.where === 'home' ? 'your trash' : t.where].filter(Boolean).join(' · ')}
                </span>
              </div>
              {listed.has(t.path)
                ? <span className="muted">In the list</span>
                : <Button size="sm" disabled={wiping} onClick={() => onAdd([t])}>Add</Button>}
            </div>
          ))}
          {trash.items.length > 200 && <p className="muted">and {trash.items.length - 200} more. <b>Add all</b> includes them.</p>}
          {trash.truncated && <p className="muted">There are more than {trash.items.length} items. Wipe these, then refresh to see the rest.</p>}
        </div>
      )}
    </Card>
  )
}
