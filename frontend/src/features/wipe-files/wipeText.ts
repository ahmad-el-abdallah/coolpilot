import type { WipeDriveEntry, WipeItem, WipeResult, WipeSpaceResult, WipeStatus, WipeVerdict } from './types'

export function size(bytes: number | undefined | null): string {
  let n = bytes ?? 0
  if (n < 1000) return `${n} B`
  const units = ['kB', 'MB', 'GB', 'TB', 'PB']
  let i = -1
  do { n /= 1000; i++ } while (n >= 1000 && i < units.length - 1)
  return `${n >= 100 ? n.toFixed(0) : n.toFixed(1)} ${units[i]}`
}

export const plural = (n: number, one: string, many = `${one}s`) => `${n} ${n === 1 ? one : many}`

export function list(items: string[]): string {
  if (items.length <= 1) return items.join('')
  return `${items.slice(0, -1).join(', ')} and ${items[items.length - 1]}`
}

export const nameOf = (path: string) => (path === '/' ? '/' : path.slice(path.lastIndexOf('/') + 1))
export const folderOf = (path: string) => { const i = path.lastIndexOf('/'); return i <= 0 ? '/' : path.slice(0, i) }

export function driveName(mountPoint: string) {
  return mountPoint === '/' ? "This computer's main drive" : mountPoint
}

export function itemDetails(it: WipeItem): string {
  if (it.scanning || it.blocked) return ''
  const parts: string[] = []
  if (it.type === 'folder') parts.push(plural(it.files ?? 0, 'file'))
  parts.push(size(it.bytes))
  if (it.hidden) parts.push(`${it.hidden} hidden`)
  if (it.drive?.encrypted) parts.push('encrypted drive')
  return parts.join(' · ')
}

export function itemWarnings(it: WipeItem): string[] {
  const lines: string[] = []
  if (it.scanning || it.blocked) return lines
  if (it.otherNames) {
    lines.push(it.otherNamesKeepContents
      ? `${plural(it.otherNames, 'other name')} elsewhere keep the same contents.`
      : `${plural(it.otherNames, 'other name')} elsewhere share these contents and will be emptied too.`)
  }
  if (it.openIn?.length) lines.push(`Open in ${list(it.openIn)}.`)
  if (it.readOnly) lines.push(`${plural(it.readOnly, 'read-only item')}.`)
  if (it.keptCount) {
    lines.push(`${plural(it.keptCount, 'item')} inside will be kept:`)
    for (const k of it.kept ?? []) lines.push(`${k.path}: ${k.detail}`)
  }
  return lines
}

/** What happened to a line after the wipe: the kept promise, or the worst that happened. */
export function outcome(it: WipeItem, r: WipeResult | undefined): string {
  if (it.blocked) return 'blocked'
  if (!r) return it.verdict ?? 'blocked'
  if (r.complete) return r.level
  if (r.partly || r.emptied) return 'partly'
  return r.removed ? 'some' : 'untouched'
}

export const OUTCOME_LABEL: Record<string, string> = {
  wiped: 'Wiped', cleaned: 'Cleaned', deleted: 'Deleted', blocked: 'Blocked',
  partly: 'Partly overwritten', some: 'Partly removed', untouched: 'Untouched',
}

export function resultReason(it: WipeItem, r: WipeResult | undefined): string {
  if (!r || it.blocked || r.complete) return it.detail ?? ''
  if (r.removed === 0 && r.problemCount === 0) return 'Stopped before this was touched.'
  return `${plural(r.removed, 'file')} removed. ${plural(r.expected - r.removed, 'file')} left.`
}

export function problemLines(r: WipeResult): string[] {
  const lines = r.problems.map((p) => {
    let text = p.detail
    if (p.state === 'partly') text = `Partly overwritten. ${text}`.trim()
    else if (p.state === 'emptied') text = `Its contents are gone, but its name is still there. ${text}`.trim()
    return p.path ? `${p.path}: ${text}` : text
  })
  if (r.problemCount > r.problems.length) lines.push(`and ${r.problemCount - r.problems.length} more`)
  return lines
}

/** How long a drive takes to fill, from what its kind usually manages. */
export function duration(bytes: number, media: string): string {
  const rate = media === 'ssd' ? 400e6 : media === 'hdd' ? 100e6 : media === 'flash' ? 30e6 : 50e6
  const minutes = Math.floor(bytes / rate / 60)
  if (minutes >= 90) return plural(Math.floor((minutes + 30) / 60), 'hour')
  return plural(Math.max(minutes, 1), 'minute')
}

export function seconds(s: number): string {
  const n = Math.max(0, Math.round(s))
  const h = Math.floor(n / 3600), m = Math.floor((n % 3600) / 60), sec = n % 60
  return h ? `${h}h ${String(m).padStart(2, '0')}m` : m ? `${m}m ${String(sec).padStart(2, '0')}s` : `${sec}s`
}

export function driveKind(d: WipeDriveEntry): string {
  switch (d.media) {
    case 'hdd': return d.usb ? 'USB hard disk' : 'hard disk'
    case 'ssd': return 'SSD'
    case 'flash': return 'USB stick or card'
    default: return 'unknown type of drive'
  }
}

/** What encryption changes, said once and the same everywhere: for a file or a drive on LUKS or VeraCrypt. */
export const ENCRYPTED_NOTE = 'This drive is encrypted (LUKS or VeraCrypt). Encryption is the best protection for deleted data: without the key, what is left on the drive is unreadable, so "Cleaned" matters less here. That only holds while the drive is locked. Before you sell or give it away, use the drive\'s own secure erase.'

export function driveWarnings(d: WipeDriveEntry): string[] {
  const lines = [`Writes up to ${size(Math.max(0, d.free - d.reserve))} of random data, then deletes it again.`]
  if (d.system) lines.push(`Keeps ${size(d.reserve)} free so the desktop keeps working.`)
  if (d.media === 'ssd' || d.media === 'flash') lines.push('Fills the whole drive once, which wears flash memory a little. Do it only now and then.')
  if (d.filesystem === 'btrfs') lines.push("Snapshots keep their own copies of old files, and this doesn't remove them.")
  lines.push('What it writes is random, with a small marker (16 bytes in every 4 KiB), so a later scan can tell the space was wiped by CoolPilot. Anyone who looks can see that the drive was wiped.')
  if (d.encrypted) lines.push(ENCRYPTED_NOTE)
  lines.push("Can't reach small file remnants, old names in the filesystem's own records, or an SSD's hidden spare area.")
  return lines
}

export function spaceHeading(r: WipeSpaceResult): string {
  return r.end === 'full' && r.cleaned
    ? `Free space wiped on ${driveName(r.drive)}`
    : `Free space only partly wiped on ${driveName(r.drive)}`
}

export function spaceLines(r: WipeSpaceResult): string[] {
  const lines: string[] = []
  const written = size(r.written)
  switch (r.end) {
    case 'full': lines.push(`All of the free space was overwritten (${written}), then the temporary files were deleted.`); break
    case 'reserve': lines.push(`Stopped with ${size(r.reserve)} still free, as planned, so the system keeps working. ${written} was overwritten.`); break
    case 'metadata-low': lines.push(`Stopped early because the filesystem was running low on room for its own records. ${written} was overwritten.`); break
    case 'stopped': lines.push(`You stopped it. ${written} of the free space was overwritten, and the rest was not.`); break
    case 'failed': lines.push(`Something went wrong: ${r.error} ${written} was overwritten.`); break
  }
  const unreached = r.keptBySystem + r.unwritable
  if (unreached >= 64 << 10) lines.push(`At least ${size(unreached)} of the free space can't be reached, because the system keeps it for itself. Old data there may remain.`)
  if (!r.cleaned) lines.push(`The temporary files could not be removed, so the drive is still full. CoolPilot offers to remove ${r.leftover} here.`)
  if (!r.awake) lines.push("The computer wasn't stopped from going to sleep, which may have paused the wipe.")
  lines.push("Not reached: small file remnants, old names in the filesystem's own records, and an SSD's hidden spare area.")
  return lines
}

// ------------------------------------------------------------------ badges
export const OUTCOME_TONE: Record<string, 'good' | 'warn' | 'bad' | 'info'> = {
  wiped: 'good', cleaned: 'info', deleted: 'warn', blocked: 'bad', partly: 'bad', some: 'warn', untouched: 'info', scanning: 'info',
}

export const LEGEND: { id: WipeVerdict; text: string }[] = [
  { id: 'wiped', text: 'Overwritten where it was stored, then deleted. Nothing is left to recover on this kind of drive.' },
  { id: 'cleaned', text: 'Overwritten and deleted, but the drive may keep a hidden copy (an SSD or USB adapter moving data around, a snapshot).' },
  { id: 'deleted', text: "Only deleted: this drive can't overwrite in place, so the contents may be recoverable until the space is reused." },
  { id: 'blocked', text: 'Refused and left alone, such as system files, your home folder or a mounted drive.' },
]

export const FOUND_LABEL: Record<string, string> = { recoverable: 'May still be there', partly: 'Partly overwritten', wiped: 'Wiped', unreadable: 'Name only', unknown: 'Too small to tell' }
export const FOUND_TONE: Record<string, 'good' | 'warn' | 'bad' | 'info'> = { recoverable: 'bad', partly: 'warn', wiped: 'good', unreadable: 'info', unknown: 'info' }
export const foundSummary = (f: NonNullable<WipeStatus['find']>) =>
  [f.recoverable ? `${f.recoverable} may still be there` : '', f.partly ? `${f.partly} partly overwritten` : '', f.wiped ? `${f.wiped} wiped` : '',
    f.unreadable ? `${f.unreadable} name only` : '', f.unknown ? `${f.unknown} too small to tell` : ''].filter(Boolean).join(', ') + '.'
