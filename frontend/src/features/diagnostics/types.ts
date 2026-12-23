export type DiagStatus = {
  available: boolean; running: boolean; test: string | null; minutes: number | null; started: number | null
  output: string[]; tests: string[]; areas: Record<string, string>
}

export type DiagLog = { name: string; test: string; lines: number; marks: number; first: string | null; last: string | null }
export type Boot = { index: number; boot_id: string; start: number; end: number; ending: 'running' | 'clean' | 'crash' | 'unknown'; minutes: number }

export type HistoryPoint = {
  t: number; cpu: number | null; cpu_max: number | null; gpu: number | null; gpu_max: number | null
  usage: number | null; bat_w: number | null; fan: number | null
  ac: number | null; stab: number | null; n: number
}

export type HistoryData = {
  range: string; bucket: number; from: number; to: number; oldest: number | null
  points: HistoryPoint[]; crashes: { t: number; boot: string; minutes: number }[]
}

export type BlackboxSample = {
  ts: number; cpu_temp: number | null; cpu_mhz: number | null; cpu_usage: number | null; load1: number | null
  gpu_temp: number | null; gpu_w: number | null; fan1: number | null; fan2: number | null
  bat_w: number | null; ac: number; stability: number
}

export type BlackboxStatus = {
  enabled: boolean; interval: number; running: boolean; error: string | null; db_bytes: number
  last: (BlackboxSample & { profile?: string }) | null; oldest: number | null; samples: number; crashes_kept: number
}
