export function Input({ value, onChange, placeholder, type = 'text', disabled, label, style }: {
  value: string; onChange: (e: React.ChangeEvent<HTMLInputElement>) => void; placeholder?: string; type?: 'text' | 'number'; disabled?: boolean; label?: string; style?: React.CSSProperties
}) {
  if (label) {
    return (
      <div className="input-with-label" style={style}>
        <label>{label}</label>
        <input type={type} value={value} onChange={onChange} placeholder={placeholder} disabled={disabled} />
      </div>
    )
  }
  return <input type={type} value={value} onChange={onChange} placeholder={placeholder} disabled={disabled} style={style} />
}
