import type { ReactNode } from 'react'

/** Square icon-only button; `label` is the tooltip and the accessible name. */
export function IconButton({ icon, label, onClick, kind = 'ghost', disabled, className = '' }: {
  icon: ReactNode; label: string; onClick?: (e: React.MouseEvent<HTMLButtonElement>) => void
  kind?: 'default' | 'primary' | 'danger' | 'ghost'; disabled?: boolean; className?: string
}) {
  return (
    <button type="button" className={`btn btn-sm icon-btn ${kind} ${className}`} onClick={onClick} disabled={disabled} title={label} aria-label={label}>
      {icon}
    </button>
  )
}
