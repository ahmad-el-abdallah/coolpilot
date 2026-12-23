import { useCallback, useEffect, useMemo, useState } from 'react'
import { api, type WipeDriveEntry, type WipeItem, type WipeLeftover, type WipeResult, type WipeStatus, type WipeTrash, type WipeVerdict } from '../api'
import { Badge, Button, Card, IconButton, Modal } from '../components/ui'
import { WipePicker } from '../components/WipePicker'
import { usePoll, useToast } from '../hooks'
import {
  ENCRYPTED_NOTE, OUTCOME_LABEL, driveKind, driveName, driveWarnings, duration, folderOf, itemDetails, itemWarnings, list,
  nameOf, outcome, plural, problemLines, resultReason, seconds, size, spaceHeading, spaceLines,
} from './wipeText'

const TONE: Record<string, 'good' | 'warn' | 'bad' | 'info'> = {
  wiped: 'good', cleaned: 'info', deleted: 'warn', blocked: 'bad', partly: 'bad', some: 'warn', untouched: 'info', scanning: 'info',
}

const LEGEND: { id: WipeVerdict; text: string }[] = [
  { id: 'wiped', text: 'Overwritten where it was stored, then deleted. Nothing is left to recover on this kind of drive.' },
  { id: 'cleaned', text: 'Overwritten and deleted, but the drive may keep a hidden copy (an SSD or USB adapter moving data around, a snapshot).' },
  { id: 'deleted', text: "Only deleted: this drive can't overwrite in place, so the contents may be recoverable until the space is reused." },
  { id: 'blocked', text: 'Refused and left alone, such as system files, your home folder or a mounted drive.' },
]

const FOUND_LABEL: Record<string, string> = { recoverable: 'May still be there', partly: 'Partly overwritten', wiped: 'Wiped', unreadable: 'Name only', unknown: 'Too small to tell' }
const FOUND_TONE: Record<string, 'good' | 'warn' | 'bad' | 'info'> = { recoverable: 'bad', partly: 'warn', wiped: 'good', unreadable: 'info', unknown: 'info' }
const FOUND_SUMMARY = (f: NonNullable<WipeStatus['find']>) =>
  [f.recoverable ? `${f.recoverable} may still be there` : '', f.partly ? `${f.partly} partly overwritten` : '', f.wiped ? `${f.wiped} wiped` : '',
    f.unreadable ? `${f.unreadable} name only` : '', f.unknown ? `${f.unknown} too small to tell` : ''].filter(Boolean).join(', ') + '.'

const NOTICES: Record<string, (p: string) => string> = {
  'already-listed': (p) => `${p} is already in the list.`,
  'not-absolute': (p) => `${p} isn't a full path.`,
  'trash-folder': (p) => `${p} is a trash folder. Add the items inside it (the Trash list below has Add all): wiping the folder itself would leave the records of what was in it.`,
}

const WipeEmptyIcon = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" d="M6 2h8l5 5v13a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2zm7 1.5V8h4.5L13 3.5zM8.2 12.2l1.4-1.4 2.4 2.4 2.4-2.4 1.4 1.4-2.4 2.4 2.4 2.4-1.4 1.4-2.4-2.4-2.4 2.4-1.4-1.4 2.4-2.4-2.4-2.4z" />
  </svg>
)

export function WipeFiles() {
  const { data: st, refresh } = usePoll<WipeStatus>('/wipe-files', 1000)
  const toast = useToast()
  const [picker, setPicker] = useState(false)
  const [typed, setTyped] = useState('')
  const [confirm, setConfirm] = useState(false)
  const [clearReadOnly, setClearReadOnly] = useState(false)
  const [stopAsk, setStopAsk] = useState(false)
  const [spaceDialog, setSpaceDialog] = useState(false)
  const [drives, setDrives] = useState<WipeDriveEntry[] | null>(null)
  const [pick, setPick] = useState(0)
  const [leftovers, setLeftovers] = useState<WipeLeftover[]>([])
  const [trash, setTrash] = useState<WipeTrash | null>(null)
  const [trashError, setTrashError] = useState('')
  const [imagePath, setImagePath] = useState('')

  const act = useCallback(async (fn: () => Promise<unknown>, ok?: string) => {
    try { await fn(); if (ok) toast('ok', ok); await refresh() } catch (e) { toast('error', (e as Error).message) }
  }, [refresh, toast])

  const loadLeftovers = useCallback(() => {
    api.get<{ items: WipeLeftover[] }>('/wipe-files/leftovers').then((r) => setLeftovers(r.items)).catch(() => setLeftovers([]))
  }, [])
  const loadDrives = useCallback(() => {
    api.get<{ drives: WipeDriveEntry[] }>('/wipe-files/drives').then((r) => setDrives(r.drives)).catch(() => setDrives([]))
  }, [])
  const loadTrash = useCallback(() => {
    setTrashError('')
    api.get<WipeTrash>('/wipe-files/trash').then(setTrash).catch((e: Error) => { setTrash({ items: [], truncated: false }); setTrashError(e.message) })
  }, [])
  const available = st?.available
  useEffect(() => { if (available) loadTrash() }, [available, loadTrash])
  useEffect(() => { if (available) loadLeftovers() }, [available, loadLeftovers])
  const state = st?.state, job = st?.job
  // the drive list is what the page needs after a file wipe too, to offer the free-space step
  useEffect(() => { if (available && state === 'done' && job === 'files') loadDrives() }, [available, state, job, loadDrives])
  // a wipe may have emptied part of the trash
  useEffect(() => { if (available && state === 'done' && job === 'files') loadTrash() }, [available, state, job, loadTrash])
  useEffect(() => { if (available && state === 'done' && job === 'space') loadLeftovers() }, [available, state, job, loadLeftovers])

  const results = useMemo(() => new Map((st?.results ?? []).map((r) => [r.id, r])), [st?.results])

  // Drives where a wipe could not be sure, so wiping the free space would add something.
  const suggested = useMemo(() => {
    if (!st || st.state !== 'done' || st.job !== 'files' || !drives) return null
    const mounts = new Set<string>()
    for (const it of st.items) {
      const r = results.get(it.id)
      if (it.blocked || !r || !r.removed || it.verdict === 'wiped' || !it.drive || it.drive.filesystem === 'nfs') continue
      mounts.add(it.drive.mountPoint)
    }
    return drives.find((d) => mounts.has(d.mountPoint)) ?? null
  }, [st, drives, results])

  if (!st) return <div className="page"><Card><p className="muted">Loading…</p></Card></div>

  if (!st.available) {
    return (
      <div className="page">
        <Card title="Wipe files" subtitle="Overwrite files so they can't be recovered, and see how sure that is before you start.">
          <p className="banner info">
            The wipe helper isn't installed. It is a small program (<code>coolpilot-wipe</code>) that CoolPilot builds when
            CMake and Qt 6 are present. Install those and run <code>sudo ./install.sh</code> again.
          </p>
        </Card>
      </div>
    )
  }

  const reviewing = st.state === 'review'
  const wiping = st.state === 'wiping'
  const done = st.state === 'done'
  const list_ = st.items
  const known = list_.filter((i) => !i.scanning && !i.blocked)
  const total = (k: 'files' | 'bytes' | 'readOnly' | 'otherNames') => known.reduce((s, i) => s + (i[k] ?? 0), 0)
  const add = (paths: string[]) => { setPicker(false); void act(() => api.post('/wipe-files/add', { paths })) }
  const listed = new Set(list_.map((i) => i.path))
  const trashLeft = (trash?.items ?? []).filter((t) => !listed.has(t.path))
  // the backend takes at most 500 paths at a time
  const addTrash = (items: { path: string }[]) => {
    void act(async () => {
      for (let i = 0; i < items.length; i += 500) await api.post('/wipe-files/add', { paths: items.slice(i, i + 500).map((t) => t.path) })
    })
  }
  const addTyped = () => { const p = typed.trim(); if (p) { setTyped(''); add([p]) } }

  const openSpace = () => {
    setPick(0); setDrives(null); loadDrives(); setSpaceDialog(true)
  }
  const startSpace = (d: WipeDriveEntry) => {
    setSpaceDialog(false)
    void act(() => api.post('/wipe-files/space', { folder: d.folder }))
  }

  const promises = (['wiped', 'cleaned', 'deleted', 'blocked'] as WipeVerdict[]).flatMap((level) => {
    const n = list_.filter((i) => !i.scanning && i.verdict === level).length
    if (!n) return []
    const items = plural(n, 'item')
    return [{
      level,
      text: level === 'wiped' ? `${items}: overwritten and gone`
        : level === 'cleaned' ? `${items}: the drive may keep old copies`
          : level === 'deleted' ? `${items}: only deleted, so the contents may be recoverable`
            : `${items}: blocked, and left alone`,
    }]
  })
  const cautions: string[] = []
  if (total('otherNames')) cautions.push(`${plural(total('otherNames'), 'other name')} elsewhere share contents with these files.`)
  const programs = [...new Set(known.flatMap((i) => i.openIn ?? []))]
  if (programs.length) cautions.push(`Open in ${list(programs)}.`)

  const removedTotal = list_.reduce((s, i) => s + (results.get(i.id)?.removed ?? 0), 0)
  const leftTotal = list_.reduce((s, i) => { const r = results.get(i.id); return s + (r && !i.blocked ? r.expected - r.removed : 0) }, 0)

  const p = st.progress
  const fraction = p.bytesTotal ? Math.min(1, (p.bytesDone ?? 0) / p.bytesTotal) : 0

  return (
    <div className="page">
      {leftovers.length > 0 && !wiping && (
        <p className="banner warn wipe-left">
          <span>
            {plural(leftovers.length, 'leftover folder')} from an interrupted wipe of free space {leftovers.length === 1 ? 'is' : 'are'} using{' '}
            {size(leftovers.reduce((s, l) => s + l.bytes, 0))}. It can fill a drive until it is removed.
          </span>
          <Button size="sm" onClick={() => void act(async () => { const r = await api.post<{ items: WipeLeftover[] }>('/wipe-files/leftovers/remove'); setLeftovers(r.items) })}>Remove</Button>
        </p>
      )}

      <Card
        title={<>Secure wipe {wiping && <Badge tone="warn">{st.job === 'space' ? 'wiping free space…' : 'wiping…'}</Badge>}</>}
        subtitle="Overwrites files where they are stored, then deletes them, and tells you beforehand how sure it can be that they're gone."
        actions={!wiping && (
          <>
            <Button onClick={() => setPicker(true)}>Add files or folders…</Button>
            <Button onClick={openSpace}>Wipe free space…</Button>
          </>
        )}
      >
        {st.error && <p className="banner bad" style={{ marginBottom: 10 }}>{st.error}</p>}
        {known.some((i) => i.drive?.encrypted) && <p className="banner info" style={{ marginBottom: 10 }}>{ENCRYPTED_NOTE}</p>}
        {st.notice && <p className="banner info" style={{ marginBottom: 10 }}>{NOTICES[st.notice.kind]?.(st.notice.path) ?? st.notice.path}</p>}

        {/* free-space job */}
        {st.job === 'space' && (wiping || done) && (
          <div className="wipe-space">
            {done && st.space
              ? (
                <>
                  <h3 className="wipe-space-title">{spaceHeading(st.space)}</h3>
                  {spaceLines(st.space).map((l, i) => <p key={i} className={i === spaceLines(st.space!).length - 1 ? 'muted' : ''}>{l}</p>)}
                </>
              )
              : <p>Filling the free space with random data, then deleting it. The temporary files are removed when this ends or is stopped.</p>}
          </div>
        )}

        {/* the list */}
        {st.job === 'files' && list_.length === 0 && (
          <div className="wipe-empty">
            <span className="wipe-empty-icon"><WipeEmptyIcon /></span>
            <p><b>Nothing to wipe yet</b></p>
            <p className="muted">Choose files or folders, or paste a path. Nothing is changed until you confirm.</p>
            <div className="wipe-add">
              <input value={typed} onChange={(e) => setTyped(e.target.value)} onKeyDown={(e) => e.key === 'Enter' && addTyped()}
                placeholder="/home/you/Downloads/passport-scan.pdf" spellCheck={false} aria-label="Path to add" />
              <Button onClick={addTyped} disabled={!typed.trim()}>Add</Button>
              <Button kind="primary" onClick={() => setPicker(true)}>Browse…</Button>
            </div>
          </div>
        )}
        {st.job === 'files' && list_.length > 0 && (
          <div className="wipe-list">
            {list_.map((it) => <Row key={it.id} it={it} result={results.get(it.id)} done={done} editable={reviewing}
              onRemove={() => void act(() => api.post('/wipe-files/remove', { id: it.id }))} />)}
          </div>
        )}

        {/* progress */}
        {wiping && (
          <div className="wipe-progress">
            <div className="wipe-bar" role="progressbar" aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round(fraction * 100)}>
              <span style={{ width: `${fraction * 100}%` }} />
            </div>
            <div className="wipe-progress-row">
              <span>
                {st.stopping ? 'Stopping at the next safe place…'
                  : `${size(p.bytesDone)} of ${size(p.bytesTotal)} ${st.job === 'space' ? 'written' : 'overwritten'}`}
                {st.job === 'files' && p.filesTotal ? ` · ${p.filesDone ?? 0} of ${plural(p.filesTotal, 'file')}` : ''}
              </span>
              <span className="muted">{p.speed ? `${size(p.speed)}/s · ` : ''}{seconds(p.elapsed ?? 0)}</span>
            </div>
            {st.job === 'files' && p.path && <p className="muted wipe-current" title={p.path}>{p.path}</p>}
            <div className="row end"><Button kind="danger" disabled={st.stopping} onClick={() => setStopAsk(true)}>Stop</Button></div>
          </div>
        )}

        {/* footer */}
        {st.job === 'files' && list_.length > 0 && !wiping && (
          <div className="wipe-footer">
            <span className="wipe-summary">
              {done
                ? <>{plural(removedTotal, 'file')} removed.{leftTotal > 0 && ` ${plural(leftTotal, 'file')} left.`}</>
                : <>{plural(total('files'), 'file')} · {size(total('bytes'))}{st.scanning > 0 && <span className="muted"> · checking…</span>}</>}
            </span>
            <span className="row" style={{ marginTop: 0 }}>
              <Button onClick={() => void act(() => api.post('/wipe-files/clear'))}>{done ? 'New list' : 'Clear'}</Button>
              {reviewing && <Button kind="danger" disabled={!st.ready} onClick={() => { setClearReadOnly(false); setConfirm(true) }}>Wipe…</Button>}
            </span>
          </div>
        )}
        {done && st.job === 'space' && (
          <div className="wipe-footer">
            <span className="wipe-summary">{size(st.space?.written)} written</span>
            <Button onClick={() => void act(() => api.post('/wipe-files/clear'))}>New list</Button>
          </div>
        )}

        {suggested && (
          <div className="wipe-offer">
            <div>
              <b>Some of this may still be on {driveName(suggested.mountPoint)}.</b>
              <p className="muted">Wiping the free space overwrites what deleted files left behind on that drive.</p>
            </div>
            <Button kind="primary" onClick={() => { setPick(drives!.indexOf(suggested)); setSpaceDialog(true) }}>Wipe free space…</Button>
          </div>
        )}
      </Card>

      <Card
        title="Trash"
        subtitle="Things you deleted that are still on the drive. Add them to the list to wipe them for good, together with the record of where they came from."
        actions={!wiping && (
          <>
            <Button onClick={loadTrash}>Refresh</Button>
            <Button disabled={trashLeft.length === 0} onClick={() => addTrash(trashLeft)}>Add all</Button>
          </>
        )}
      >
        {trashError && <p className="banner bad">{trashError}</p>}
        {!trash && <p className="muted">Looking in the trash…</p>}
        {trash && trash.items.length === 0 && !trashError && <p className="muted">Your trash is empty, on this computer's drives.</p>}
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
                  : <Button size="sm" disabled={wiping} onClick={() => addTrash([t])}>Add</Button>}
              </div>
            ))}
            {trash.items.length > 200 && <p className="muted">and {trash.items.length - 200} more. <b>Add all</b> includes them.</p>}
            {trash.truncated && <p className="muted">There are more than {trash.items.length} items. Wipe these, then refresh to see the rest.</p>}
          </div>
        )}
      </Card>

      <Card
        title="Find deleted files"
        subtitle="A read-only look at a disk image for deleted files that may still be there. Nothing is changed, and nothing is wiped by looking."
      >
        <div className="wipe-add">
          <input value={imagePath} onChange={(e) => setImagePath(e.target.value)} placeholder="/path/to/disk.img (one filesystem, not a whole disk)"
            spellCheck={false} aria-label="Disk image to look in" onKeyDown={(e) => e.key === 'Enter' && imagePath.trim() && void act(() => api.post('/wipe-files/find', { path: imagePath.trim() }))} />
          <Button disabled={!imagePath.trim() || st.find?.state === 'running'} onClick={() => void act(() => api.post('/wipe-files/find', { path: imagePath.trim() }))}>Look</Button>
        </div>
        {st.find?.state === 'running' && <p className="muted" style={{ marginTop: 10 }}>Looking in {st.find.path}…</p>}
        {st.find?.state === 'done' && st.find.error && <p className="banner bad" style={{ marginTop: 10 }}>{st.find.error}</p>}
        {st.find?.state === 'done' && !st.find.error && (
          <div style={{ marginTop: 10 }}>
            {(st.find.total ?? 0) === 0
              ? <p className="muted">Nothing found by this scan. That does not mean nothing can be recovered: ext4 clears a deleted file's record, and a scan never sees what a different tool left.</p>
              : (
                <>
                  <p>
                    {plural(st.find.total ?? 0, 'deleted file')}: {FOUND_SUMMARY(st.find)}
                  </p>
                  <div className="wipe-trash">
                    {(st.find.files ?? []).slice(0, 200).map((f, i) => (
                      <div key={i} className="wipe-trash-row">
                        <div className="wipe-name" title={f.name}><b>{nameOf(f.name)}</b><span className="muted">{folderOf(f.name)}</span></div>
                        <span className="muted">{size(f.size)}</span>
                        <Badge tone={FOUND_TONE[f.state]}>{FOUND_LABEL[f.state]}</Badge>
                      </div>
                    ))}
                    {(st.find.truncated || (st.find.files?.length ?? 0) > 200) && <p className="muted">There are more than are shown.</p>}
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

      <Card title="What the badges mean" subtitle="Shown before the wipe as a promise, and after it as what was kept.">
        <div className="wipe-legend">
          {LEGEND.map((l) => (
            <div key={l.id}><Badge tone={TONE[l.id]}>{OUTCOME_LABEL[l.id]}</Badge><span className="muted">{l.text}</span></div>
          ))}
        </div>
        <p className="muted" style={{ marginTop: 10 }}>
          Encrypted drives (LUKS, VeraCrypt) protect deleted data best: without the key it is unreadable, so "Cleaned" matters less there.
          Wiping never reaches backups, cloud copies, snapshots, thumbnails, app caches or remapped sectors. Before you sell or give away an SSD, use the drive's own secure erase.
          The helper runs as {st.user ? <b>{st.user}</b> : 'your desktop user'}, never as root.
        </p>
      </Card>

      {picker && <WipePicker onAdd={add} onClose={() => setPicker(false)} />}

      {confirm && (
        <Modal
          title={`Wipe ${plural(total('files'), 'file')} (${size(total('bytes'))})?`} onClose={() => setConfirm(false)}
          actions={<div className="row end" style={{ marginTop: 0 }}>
            <Button onClick={() => setConfirm(false)}>Cancel</Button>
            <Button kind="danger" onClick={() => { setConfirm(false); void act(() => api.post('/wipe-files/wipe', { clear_read_only: clearReadOnly })) }}>Wipe</Button>
          </div>}
        >
          <p>This can't be undone.</p>
          <ul className="wipe-promises">
            {promises.map((x) => <li key={x.level}><Badge tone={TONE[x.level]}>{OUTCOME_LABEL[x.level]}</Badge> {x.text}</li>)}
          </ul>
          {cautions.map((c, i) => <p key={i} className="banner warn" style={{ marginTop: 0 }}>{c}</p>)}
          {total('readOnly') > 0 && (
            <label className="wipe-check">
              <input type="checkbox" checked={clearReadOnly} onChange={(e) => setClearReadOnly(e.target.checked)} />
              Also delete {plural(total('readOnly'), 'read-only item')}
            </label>
          )}
        </Modal>
      )}

      {stopAsk && (
        <Modal
          title={st.job === 'space' ? 'Stop wiping free space?' : 'Stop the wipe?'} onClose={() => setStopAsk(false)}
          actions={<div className="row end" style={{ marginTop: 0 }}>
            <Button onClick={() => setStopAsk(false)}>Keep going</Button>
            <Button kind="danger" onClick={() => { setStopAsk(false); void act(() => api.post('/wipe-files/stop')) }}>Stop</Button>
          </div>}
        >
          <p>{st.job === 'space'
            ? 'It stops at the next safe place and deletes the temporary files. The free space it has not reached stays as it was.'
            : 'It stops at the next safe place. Files already wiped stay gone; the rest are left as they are.'}</p>
        </Modal>
      )}

      {spaceDialog && (
        <Modal
          title="Wipe free space" onClose={() => setSpaceDialog(false)}
          actions={<div className="row end" style={{ marginTop: 0 }}>
            <Button onClick={() => setSpaceDialog(false)}>Cancel</Button>
            <Button kind="primary" disabled={!drives?.[pick]} onClick={() => drives?.[pick] && startSpace(drives[pick])}>Start</Button>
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
      )}
    </div>
  )
}

function Row({ it, result, done, editable, onRemove }: {
  it: WipeItem; result: WipeResult | undefined; done: boolean; editable: boolean; onRemove: () => void
}) {
  const level = it.scanning ? 'scanning' : done ? outcome(it, result) : (it.verdict ?? 'blocked')
  const label = it.scanning ? 'Checking…' : done ? OUTCOME_LABEL[level] : (it.label ?? '')
  const reason = it.scanning ? '' : done ? resultReason(it, result) : (it.detail ?? '')
  const lines = done ? (result ? problemLines(result) : []) : itemWarnings(it)
  if (done && result?.record === 'removed') {
    lines.push(result.recordLevel === 'wiped' ? 'Its trash record, which said where it came from, is wiped too.'
      : 'Its trash record (where it came from) was removed with it, but as a small file it may be recoverable until the free space is wiped.')
  }
  if (done && result?.record === 'kept') lines.push('Its trash record is still there, because the item is.')
  if (done && result?.record === 'failed') lines.push("Its trash record (where it came from) could not be wiped and is still in the trash's info folder.")
  const hidden = !done && it.type === 'folder' ? (it.hiddenPaths ?? []) : []
  const more = (it.hidden ?? 0) - hidden.length
  return (
    <div className={`wipe-row ${level}`}>
      <div className="wipe-row-main">
        <Badge tone={TONE[level]}>{label}</Badge>
        <div className="wipe-name" title={it.path}>
          <b>{nameOf(it.path)}</b>
          <span className="muted">{folderOf(it.path)}</span>
        </div>
        <span className="muted wipe-details">{itemDetails(it)}</span>
        {editable && <IconButton icon="×" label="Take it off the list; the file is left alone" onClick={onRemove} />}
      </div>
      {reason && <p className="wipe-reason muted">{reason}</p>}
      {lines.map((l, i) => <p key={i} className="wipe-warn">{l}</p>)}
      {hidden.length > 0 && (
        <details className="wipe-hidden-files">
          <summary>{plural(it.hidden ?? 0, 'hidden file')} will be wiped too</summary>
          <ul>{hidden.map((h) => <li key={h}>{h}</li>)}{more > 0 && <li className="muted">and {more} more</li>}</ul>
        </details>
      )}
    </div>
  )
}
