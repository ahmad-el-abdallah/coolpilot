import type { ReactNode } from 'react'

export function Select({ value, onChange, children, disabled, style }: {
  value: string; onChange: (e: React.ChangeEvent<HTMLSelectElement>) => void; children: ReactNode; disabled?: boolean; style?: React.CSSProperties
}) {
  return (
    <select value={value} onChange={onChange} disabled={disabled} style={style} className="select">
      {children}
    </select>
  )
}
