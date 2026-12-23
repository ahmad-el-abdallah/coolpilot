export type Setting = {
  key: string
  label: string
  group: 'power' | 'cpu' | 'gpu' | 'battery' | 'display'
  kind: 'choice' | 'int' | 'bool'
  unit: string
  help: string
  keywords: string[]
  available: boolean
  value: string | number | boolean | null
  choices?: string[]
  min?: number
  max?: number
  default?: string | number | boolean
  locked?: boolean
}

export type Sensors = {
  time: number
  cpu: { temp: number | null; mhz: number | null; mhz_max: number | null; usage: number | null; load: number[]; cores: number }
  ram: { temps: (number | null)[]; used_gb: number | null; total_gb: number | null }
  ssd: { temp: number | null }
  fans: (number | null)[]
  battery: { percent: number | null; status: string | null; volts: number | null; watts: number | null; ac: boolean; health: number | null }
  gpu: {
    present: boolean; state: string | null; name?: string; temp?: number | null; watts?: number | null
    mhz?: number | null; usage?: number | null; vram_used?: number | null; vram_total?: number | null
    pstate?: string; driver?: string; error?: string
  }
  profile: string | null
}

export type Profile = {
  name: string; builtin: boolean; description?: string; boot: boolean; active: boolean
  settings: Record<string, unknown>; fans?: unknown; fans_preset?: string
}

export type ProfilesState = { profiles: Profile[]; config: { boot_profile?: string | null; active_profile?: string | null; stability_on?: boolean } }

export type CrashSummary = {
  seconds?: number; last_ts?: number; gap_to_end?: number | null
  cpu_temp_last?: number | null; cpu_temp_max?: number | null; cpu_usage_avg?: number | null; cpu_mhz_last?: number | null
  gpu_temp_max?: number | null; gpu_state?: string | null; ssd_temp_max?: number | null; ram_temp_max?: number | null
  bat_w_last?: number | null; ac?: boolean; profile?: string | null; stability?: boolean
}

export type CrashEvent = { boot: string; start: number; end: number; minutes: number; recorded: boolean; summary: CrashSummary }

export type AlertItem = {
  kind: 'cpu_hot' | 'battery_low' | 'stability_off' | 'crash'
  label: string; help: string; enabled: boolean
  threshold?: number; min?: number; max?: number; unit?: string
}

export type AlertEvent = { id: string; kind: string; ts: number; title: string; body: string; critical: boolean; sent: number | null }
export type AlertsState = { enabled: boolean; items: AlertItem[]; recent: AlertEvent[]; desktops: number; tools: string[] }
