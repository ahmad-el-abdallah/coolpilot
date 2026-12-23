export function Sparkline({ values, max, color = 'var(--accent)', height = 40 }: {
  values: (number | null | undefined)[]; max?: number; color?: string; height?: number
}) {
  const pts = values.map((v) => v ?? 0)
  if (pts.length < 2) return <svg className="spark" height={height} />
  const hi = max ?? Math.max(...pts, 1)
  const w = 100
  const d = pts.map((v, i) => `${(i / (pts.length - 1)) * w},${height - (Math.min(v, hi) / hi) * (height - 2) - 1}`).join(' ')
  return (
    <svg className="spark" viewBox={`0 0 ${w} ${height}`} preserveAspectRatio="none" height={height}>
      <polyline points={`0,${height} ${d} ${w},${height}`} fill={color} opacity="0.12" stroke="none" />
      <polyline points={d} fill="none" stroke={color} strokeWidth="1.5" vectorEffect="non-scaling-stroke" />
    </svg>
  )
}
