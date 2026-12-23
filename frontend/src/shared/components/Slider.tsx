import { useEffect, useState } from 'react'

/** Slider that only commits when released (so we don't hammer sysfs while dragging). */
export function Slider({ value, min, max, step = 1, onCommit, format, disabled, marks }: {
  value: number; min: number; max: number; step?: number
  /** return false (or a promise of false) when the change failed, to snap back */
  onCommit: (v: number) => unknown
  format?: (v: number) => string; disabled?: boolean; marks?: number[]
}) {
  const [local, setLocal] = useState(value)
  useEffect(() => setLocal(value), [value])
  const send = (v: number) => {
    setLocal(v)
    Promise.resolve(onCommit(v)).then((ok) => { if (ok === false) setLocal(value) })
  }
  const commit = () => { if (local !== value) send(local) }
  const pct = ((local - min) / (max - min || 1)) * 100
  return (
    <div className="slider">
      <input
        type="range" min={min} max={max} step={step} value={local} disabled={disabled}
        style={{ '--pct': `${pct}%` } as React.CSSProperties}
        onChange={(e) => setLocal(Number(e.target.value))}
        onPointerUp={commit} onKeyUp={commit} onBlur={commit}
      />
      <output>{format ? format(local) : local}</output>
      {marks && (
        <div className="marks">
          {marks.map((m) => (
            <button key={m} type="button" disabled={disabled} onClick={() => send(m)}>
              {format ? format(m) : m}
            </button>
          ))}
        </div>
      )}
    </div>
  )
}
