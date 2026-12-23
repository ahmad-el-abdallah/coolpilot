import type { ReactNode } from 'react'

export function Card({ title, subtitle, children, actions, id, className = '' }: {
  title?: ReactNode; subtitle?: ReactNode; children: ReactNode; actions?: ReactNode; id?: string; className?: string
}) {
  return (
    <section className={`card ${className}`} id={id}>
      {(title || actions) && (
        <header className="card-head">
          <div>
            {title && <h2>{title}</h2>}
            {subtitle && <p className="muted">{subtitle}</p>}
          </div>
          {actions && <div className="card-actions">{actions}</div>}
        </header>
      )}
      {children}
    </section>
  )
}
