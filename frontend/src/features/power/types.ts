import type { Setting } from '../../shared/api/types'

export type Fan = { fan: number; label: string; custom: boolean; points: [number, number][] }

export type FansState = {
  available: boolean; fans: Fan[]; presets?: Record<string, [number, number][]>
  mode?: 'default' | 'stability' | 'custom'; controlled_by?: 'default' | 'stability' | 'custom' | 'stability_mode'
  stability_curve?: [number, number][]
}

export type StabilityItem = {
  key: string; enabled: boolean; value: string | number | boolean; recommended: string | number | boolean
  customized: boolean; target: string | number | boolean | null; note: string | null; skip: string | null
  status: 'applied' | 'different' | 'off' | 'firmware' | 'unsupported' | null
  restore: string | number | boolean | null; setting: Setting
}

export type StabilityState = {
  on: boolean; boot: boolean; power_source: string; items: StabilityItem[]
  sections: { id: string; keys: string[]; mode: 'default' | 'stability' | 'mixed' | 'unsupported' }[]
  fans: {
    enabled: boolean; preset: string; recommended: { enabled: boolean; preset: string }
    presets: Record<string, [number, number][]>; available: boolean; status: 'applied' | 'different' | null
  }
  enabled_count: number; total_count: number
}

export type StabilityResult = { results: Record<string, string>; state: StabilityState }
export type DesktopGpuMode = 'dgpu' | 'igpu'
export type DesktopGpuDevice = { vendor: string; name: string; pci: string; card: string | null; vaapi?: string }

export type DesktopGpuState = {
  available: boolean
  configured: DesktopGpuMode
  active: DesktopGpuMode | null
  restart_required: boolean
  display_owner: DesktopGpuMode | null
  igpu: DesktopGpuDevice | null
  dgpu: DesktopGpuDevice | null
  env_file: string | null
}
