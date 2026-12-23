import { Button, Modal } from '../../shared/components'
import type { WipeDriveEntry } from './types'
import { driveKind, driveName, driveWarnings, duration, size } from './wipeText'

/** Pick a drive and start wiping its free space. */
export function FreeSpaceDialog({ drives, pick, setPick, onClose, onStart }: {
  drives: WipeDriveEntry[] | null; pick: number; setPick: (index: number) => void
  onClose: () => void; onStart: (drive: WipeDriveEntry) => void
}) {
  return (
    <Modal
      title="Wipe free space" onClose={onClose}
      actions={<div className="row end" style={{ marginTop: 0 }}>
        <Button onClick={onClose}>Cancel</Button>
        <Button kind="primary" disabled={!drives?.[pick]} onClick={() => drives?.[pick] && onStart(drives[pick])}>Start</Button>
      </div>}
    >
      <p className="muted">Fills the empty space of a drive with random data, and then deletes it again. This overwrites what earlier deleted files left behind.</p>
      {!drives && <p className="muted">Looking at the drives…</p>}
      {drives && drives.length === 0 && <p className="banner info">No drive here can be wiped. A drive needs a filesystem you can write in.</p>}
      <div className="wipe-drives" role="radiogroup">
        {(drives ?? []).map((d, i) => (
          <button key={d.folder} type="button" role="radio" aria-checked={pick === i} className={pick === i ? 'active' : ''} onClick={() => setPick(i)}>
            <b>{driveName(d.mountPoint)}</b>
            <span className="muted">
              {[d.filesystem, driveKind(d), `${size(d.free)} free of ${size(d.total)}`, d.encrypted ? 'encrypted' : ''].filter(Boolean).join(' · ')}
            </span>
          </button>
        ))}
      </div>
      {drives?.[pick] && (
        <div className="wipe-drive-notes">
          {driveWarnings(drives[pick]).map((w, i) => <p key={i} className={i === 0 ? '' : 'muted'}>{w}</p>)}
          <p className="muted">Takes a long time: roughly {duration(Math.max(0, drives[pick].free - drives[pick].reserve), drives[pick].media)} at typical speeds. The real time shows once it starts.</p>
        </div>
      )}
    </Modal>
  )
}
