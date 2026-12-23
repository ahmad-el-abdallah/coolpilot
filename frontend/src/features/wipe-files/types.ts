export type WipeVerdict = 'wiped' | 'cleaned' | 'deleted' | 'blocked'
export type WipeDrive = { mountPoint: string; filesystem: string; media: 'hdd' | 'ssd' | 'flash' | 'memory' | 'unknown'; usb: boolean; encrypted: boolean; trim: boolean }

export type WipeItem = {
  id: number; path: string; scanning?: boolean
  verdict?: WipeVerdict; label?: string; reason?: string; detail?: string; blocked?: boolean; drive?: WipeDrive
  type?: 'file' | 'folder' | 'link' | 'special'
  bytes?: number; files?: number; folders?: number; hidden?: number; hiddenPaths?: string[]; links?: number
  readOnly?: number; otherNames?: number; otherNamesKeepContents?: boolean; openIn?: string[]
  keptCount?: number; kept?: { path: string; detail: string }[]
}

export type WipeResult = {
  id: number; level: WipeVerdict; removed: number; expected: number; complete: boolean; stopped: boolean
  problems: { path: string; state: 'untouched' | 'partly' | 'emptied'; detail: string }[]
  problemCount: number; partly: number; emptied: number
  // What became of a trashed item's record of where it came from: removed with it, kept because the item
  // was, failed (the record changed or couldn't be wiped), or none (it had no record).
  record?: 'removed' | 'kept' | 'failed' | 'none'
  recordLevel?: WipeVerdict // how sure the record's own wipe was
}

export type WipeTrashItem = {
  path: string; name: string; origin: string; deleted: string; where: string
  kind: 'freedesktop' | 'windows'; type: 'file' | 'folder' | 'link' | 'special'; bytes: number
}

export type WipeTrash = { items: WipeTrashItem[]; truncated: boolean }

export type WipeSpaceResult = {
  drive: string; system: boolean; end: 'full' | 'reserve' | 'metadata-low' | 'stopped' | 'failed'
  written: number; freeAfter: number; keptBySystem: number; unwritable: number; error: string
  cleaned: boolean; leftover: string; awake: boolean; reserve: number
}

export type WipeFound = {
  state: 'running' | 'done'; path: string
  files?: { name: string; size: number; state: 'recoverable' | 'partly' | 'wiped' | 'unreadable' | 'unknown' }[]
  total?: number; truncated?: boolean; error?: string
  recoverable?: number; partly?: number; wiped?: number; unreadable?: number; unknown?: number
}

export type WipeStatus = {
  available: boolean; user: string; state: 'review' | 'wiping' | 'done'; job: 'files' | 'space'
  items: WipeItem[]; scanning: number; ready: boolean
  notice: { kind: string; path: string } | null
  progress: { path?: string; bytesDone?: number; bytesTotal?: number; filesDone?: number; filesTotal?: number; speed?: number; elapsed?: number }
  stopping: boolean; results: WipeResult[]; space: WipeSpaceResult | null; error: string | null
  find: WipeFound | null
}

export type WipeDriveEntry = WipeDrive & { folder: string; total: number; free: number; system: boolean; reserve: number }
export type WipeLeftover = { path: string; bytes: number; files: number }

export type WipeBrowse = {
  path: string; parent: string; home: string; truncated: boolean
  entries: { name: string; type: 'file' | 'folder' | 'link' | 'special'; size: number; hidden: boolean }[]
}
