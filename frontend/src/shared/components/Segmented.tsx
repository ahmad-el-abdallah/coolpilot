export function Segmented<T extends string>({ value, options, onChange, disabled, labels }: {
  value: T | null; options: T[]; onChange: (v: T) => void; disabled?: boolean; labels?: Partial<Record<T, string>>
}) {
  return (
    <div className="segmented" role="radiogroup">
      {options.map((o) => (
        <button
          key={o} type="button" role="radio" aria-checked={value === o} disabled={disabled}
          className={value === o ? 'active' : ''} onClick={() => value !== o && onChange(o)}
        >
          {labels?.[o] ?? o.replace(/_/g, ' ')}
        </button>
      ))}
    </div>
  )
}
