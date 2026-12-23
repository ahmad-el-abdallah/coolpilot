import { Badge, Card } from '../../shared/components'
import { LEGEND, OUTCOME_LABEL, OUTCOME_TONE } from './wipeText'

export function BadgeLegendCard({ user }: { user: string }) {
  return (
    <Card title="What the badges mean" subtitle="Shown before the wipe as a promise, and after it as what was kept.">
      <div className="wipe-legend">
        {LEGEND.map((l) => (
          <div key={l.id}><Badge tone={OUTCOME_TONE[l.id]}>{OUTCOME_LABEL[l.id]}</Badge><span className="muted">{l.text}</span></div>
        ))}
      </div>
      <p className="muted" style={{ marginTop: 10 }}>
        Encrypted drives (LUKS, VeraCrypt) protect deleted data best: without the key it is unreadable, so "Cleaned" matters less there.
        Wiping never reaches backups, cloud copies, snapshots, thumbnails, app caches or remapped sectors. Before you sell or give away an SSD, use the drive's own secure erase.
        The helper runs as {user ? <b>{user}</b> : 'your desktop user'}, never as root.
      </p>
    </Card>
  )
}
