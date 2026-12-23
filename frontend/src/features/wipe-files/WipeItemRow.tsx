import { Badge, IconButton } from '../../shared/components'
import type { WipeItem, WipeResult } from './types'
import { folderOf, itemDetails, itemWarnings, nameOf, outcome, OUTCOME_LABEL, OUTCOME_TONE, plural, problemLines, resultReason } from './wipeText'

/** One thing on the list: the promise before the wipe, the outcome after it. */
export function WipeItemRow({ it, result, done, editable, onRemove }: {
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
        <Badge tone={OUTCOME_TONE[level]}>{label}</Badge>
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
