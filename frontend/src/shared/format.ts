export const fmt = {
  temp: (v?: number | null) => (v == null ? '—' : `${Math.round(v)}°C`),
  ghz: (mhz?: number | null) => (mhz == null ? '—' : `${(mhz / 1000).toFixed(2)} GHz`),
  w: (v?: number | null) => (v == null ? '—' : `${v.toFixed(1)} W`),
  pct: (v?: number | null) => (v == null ? '—' : `${Math.round(v)}%`),
  rpm: (v?: number | null) => (v == null ? '—' : `${v} rpm`),
  mem: (mb?: number | null) => (mb == null ? '—' : mb >= 1024 ? `${(mb / 1024).toFixed(1)} GB` : `${Math.round(mb)} MB`),
}

export const PERFORMANCE_MODE_LABELS: Record<string, string> = { quiet: '🌙 Silent', balanced: '⚖️ Balanced', performance: '🚀 Turbo' }

export function tempTone(t?: number | null): 'good' | 'warn' | 'bad' | undefined {
  if (t == null) return undefined
  return t >= 90 ? 'bad' : t >= 80 ? 'warn' : 'good'
}

export const fmtDateTime = (t: number) =>
  new Date(t * 1000).toLocaleString([], { month: 'short', day: 'numeric', hour: '2-digit', minute: '2-digit' })
