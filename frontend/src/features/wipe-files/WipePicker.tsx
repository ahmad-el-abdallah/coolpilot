import { useCallback, useEffect, useMemo, useState } from 'react'
import { api } from '../../shared/api/client'
import { Button, Modal, Toggle } from '../../shared/components'
import type { WipeBrowse } from './types'
import { size } from './wipeText'

const FolderIcon = () => (
  <svg viewBox="0 0 24 24" width="18" height="18" aria-hidden="true"><path fill="currentColor" d="M10 4H4a2 2 0 0 0-2 2v12a2 2 0 0 0 2 2h16a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-8l-2-2z" /></svg>
)
const FileIcon = () => (
  <svg viewBox="0 0 24 24" width="18" height="18" aria-hidden="true"><path fill="currentColor" d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8l-6-6zm0 2.5L17.5 8H14V4.5z" /></svg>
)

/** Pick files and folders on this computer. A web page can't hand over real paths, so the helper lists the folders. */
export function WipePicker({ onAdd, onClose }: { onAdd: (paths: string[]) => void; onClose: () => void }) {
  const [listing, setListing] = useState<WipeBrowse | null>(null)
  const [error, setError] = useState('')
  const [typed, setTyped] = useState('')
  const [picked, setPicked] = useState<string[]>([])
  const [hidden, setHidden] = useState(false)

  const open = useCallback(async (path: string) => {
    try {
      const l = await api.get<WipeBrowse>(`/wipe-files/browse?path=${encodeURIComponent(path)}`)
      setListing(l)
      setTyped(l.path)
      setError('')
    } catch (e) {
      setError((e as Error).message)
    }
  }, [])
  useEffect(() => { void open('') }, [open])

  const join = (name: string) => `${listing!.path === '/' ? '' : listing!.path}/${name}`
  const toggle = (p: string) => setPicked((cur) => cur.includes(p) ? cur.filter((x) => x !== p) : [...cur, p])
  const shown = useMemo(() => (listing?.entries ?? []).filter((e) => hidden || !e.hidden), [listing, hidden])
  const places = listing ? [['Home', listing.home], ['Downloads', `${listing.home}/Downloads`], ['Documents', `${listing.home}/Documents`], ['Desktop', `${listing.home}/Desktop`], ['Computer', '/'], ['Drives', '/run/media']] : []

  return (
    <Modal
      title="Choose what to wipe" onClose={onClose}
      actions={
        <div className="row end" style={{ marginTop: 0 }}>
          <span className="muted" style={{ marginRight: 'auto' }}>{picked.length ? `${picked.length} selected` : 'Tick the files and folders to add'}</span>
          <Button onClick={onClose}>Cancel</Button>
          <Button kind="primary" disabled={!picked.length} onClick={() => onAdd(picked)}>Add {picked.length || ''}</Button>
        </div>
      }
    >
      <div className="wipe-picker">
        <div className="wipe-places">
          {places.map(([name, path]) => (
            <button key={name} type="button" className={listing?.path === path ? 'active' : ''} onClick={() => void open(path)}>{name}</button>
          ))}
        </div>
        <form className="wipe-path" onSubmit={(e) => { e.preventDefault(); void open(typed) }}>
          <Button size="sm" disabled={!listing?.parent} onClick={() => listing && void open(listing.parent)} title="Up one folder">↑ Up</Button>
          <input value={typed} onChange={(e) => setTyped(e.target.value)} spellCheck={false} aria-label="Folder" />
          <label className="wipe-hidden"><Toggle checked={hidden} onChange={setHidden} label="Show hidden files" /> Hidden</label>
        </form>
        {error && <p className="banner bad">{error}</p>}
        <div className="wipe-files" role="list">
          {listing && !shown.length && !error && <p className="muted" style={{ padding: 12 }}>This folder is empty.</p>}
          {listing && shown.map((e) => {
            const p = join(e.name)
            return (
              <div key={e.name} role="listitem" className={`wipe-file ${picked.includes(p) ? 'picked' : ''}`}>
                <input type="checkbox" checked={picked.includes(p)} onChange={() => toggle(p)} aria-label={`Select ${e.name}`} />
                <span className="wipe-file-icon">{e.type === 'folder' ? <FolderIcon /> : <FileIcon />}</span>
                {e.type === 'folder'
                  ? <button type="button" className="wipe-file-name link" onClick={() => void open(p)} title="Open this folder">{e.name}</button>
                  : <span className="wipe-file-name" onClick={() => toggle(p)}>{e.name}{e.type === 'link' ? ' (link)' : ''}</span>}
                <span className="muted wipe-file-size">{e.type === 'file' ? size(e.size) : ''}</span>
              </div>
            )
          })}
          {listing?.truncated && <p className="muted" style={{ padding: 12 }}>Only the first 5000 entries are shown.</p>}
        </div>
      </div>
    </Modal>
  )
}
