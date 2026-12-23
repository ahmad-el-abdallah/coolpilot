import type { ReactNode } from 'react'

export function Button({ children, onClick, kind = 'default', disabled, type = 'button', title, size, icon, className = '' }: {
  children?: ReactNode; onClick?: (e: React.MouseEvent<HTMLButtonElement>) => void; kind?: 'default' | 'primary' | 'danger' | 'ghost'
  disabled?: boolean; type?: 'button' | 'submit'; title?: string; size?: 'sm' | 'md'; icon?: ReactNode; className?: string
}) {
  return (
    <button type={type} className={`btn ${kind} ${size ? `btn-${size}` : ''} ${icon ? 'has-icon' : ''} ${className}`} onClick={onClick} disabled={disabled} title={title}>
      {icon && <span className="btn-icon">{icon}</span>}
      {children}
    </button>
  )
}
