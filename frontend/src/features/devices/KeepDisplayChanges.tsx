import { useEffect, useState } from 'react'
import { Button, Modal } from '../../shared/components'

/** "Keep these display settings?" The service undoes the change by itself when the time is up,
 * so it also works when this dialog is on a display that went dark. */
export function KeepDisplayChanges({ seconds, busy, onKeep, onRevert, onTimeUp }: {
  seconds: number; busy: boolean; onKeep: () => void; onRevert: () => void; onTimeUp: () => void
}) {
  const [left, setLeft] = useState(seconds)
  useEffect(() => setLeft(seconds), [seconds])
  useEffect(() => {
    const id = setInterval(() => setLeft((v) => Math.max(0, v - 1)), 1000)
    return () => clearInterval(id)
  }, [])
  useEffect(() => { if (left === 0) onTimeUp() }, [left, onTimeUp])

  return (
    <Modal
      title="Keep these display settings?" onClose={() => {}}
      actions={<>
        <Button onClick={onRevert} disabled={busy}>Revert</Button>
        <Button kind="primary" onClick={onKeep} disabled={busy}>Keep changes</Button>
      </>}
    >
      <p role="timer">Going back to the previous settings in {left} {left === 1 ? 'second' : 'seconds'}.</p>
    </Modal>
  )
}
