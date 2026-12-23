import { Badge, Button, Card } from '../../shared/components'
import type { WipeStatus } from './types'
import { folderOf, FOUND_LABEL, foundSummary, FOUND_TONE, nameOf, plural, size } from './wipeText'

/** Look in a disk image for deleted files that may still be there. */
export function FindDeletedCard({ find, path, setPath, onLook }: {
  find: WipeStatus['find']; path: string; setPath: (path: string) => void; onLook: () => void
}) {
  return (
    <Card
      title="Find deleted files"
      subtitle="A read-only look at a disk image for deleted files that may still be there. Nothing is changed, and nothing is wiped by looking."
    >
      <div className="wipe-add">
        <input value={path} onChange={(e) => setPath(e.target.value)} placeholder="/path/to/disk.img (one filesystem, not a whole disk)"
          spellCheck={false} aria-label="Disk image to look in" onKeyDown={(e) => e.key === 'Enter' && path.trim() && onLook()} />
        <Button disabled={!path.trim() || find?.state === 'running'} onClick={onLook}>Look</Button>
      </div>
      {find?.state === 'running' && <p className="muted" style={{ marginTop: 10 }}>Looking in {find.path}…</p>}
      {find?.state === 'done' && find.error && <p className="banner bad" style={{ marginTop: 10 }}>{find.error}</p>}
      {find?.state === 'done' && !find.error && (
        <div style={{ marginTop: 10 }}>
          {(find.total ?? 0) === 0
            ? <p className="muted">Nothing found by this scan. That does not mean nothing can be recovered: ext4 clears a deleted file's record, and a scan never sees what a different tool left.</p>
            : (
              <>
                <p>
                  {plural(find.total ?? 0, 'deleted file')}: {foundSummary(find)}
                </p>
                <div className="wipe-trash">
                  {(find.files ?? []).slice(0, 200).map((f, i) => (
                    <div key={i} className="wipe-trash-row">
                      <div className="wipe-name" title={f.name}><b>{nameOf(f.name)}</b><span className="muted">{folderOf(f.name)}</span></div>
                      <span className="muted">{size(f.size)}</span>
                      <Badge tone={FOUND_TONE[f.state]}>{FOUND_LABEL[f.state]}</Badge>
                    </div>
                  ))}
                  {(find.truncated || (find.files?.length ?? 0) > 200) && <p className="muted">There are more than are shown.</p>}
                </div>
              </>
            )}
          <p className="muted" style={{ marginTop: 10 }}>
            <b>May still be there</b> means its contents read back and nothing marks them as wiped. It is not a promise that they can be restored.
            <b> Wiped</b> is shown only for space that CoolPilot overwrote itself, which it marks; space overwritten by another tool looks like intact contents here.
            To wipe a deleted file, wipe the drive's free space. A name and size can stay in the filesystem's own records either way.
          </p>
        </div>
      )}
    </Card>
  )
}
