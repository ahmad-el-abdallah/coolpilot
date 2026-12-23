export type PointerSide = { available: boolean; value: number | null; min: number; max: number }
export type PointerState = { desktop: string | null; touchpad: PointerSide; mouse: PointerSide }
export type HyprInputLua = { available: boolean; content: string | null; path: string | null; backup?: string | null }
export type KeyboardRgbMode = 'static' | 'breathing' | 'color_cycle' | 'strobe'
export type KeyboardRgbState = { available: boolean; mode: KeyboardRgbMode; rgb: [number, number, number]; speed: number }

export type MonitorInfo = {
  name: string; description: string | null
  width: number; height: number; refresh_rate: number | null
  x: number; y: number; scale: number; transform: number
  focused: boolean; disabled: boolean; mirror_of: string | null
  available_modes: string[]
}

export type MonitorsState = { available: boolean; monitors: MonitorInfo[] }

export type MonitorArrangeItem = {
  name: string; enabled: boolean; x: number; y: number; mode: string
  scale: number; transform: number; primary: boolean; mirror_of: string | null
}

export type WorkspaceWindow = { address: string; title: string; class: string; floating: boolean }
export type WorkspaceSlot = { id: number; monitor: string | null; active: boolean; windows: WorkspaceWindow[] }
export type WorkspacesState = { available: boolean; workspaces: WorkspaceSlot[] }
export type NightLightMode = 'off' | 'permanent' | 'schedule'

export type NightLightState = {
  available: boolean; daemon_running: boolean; live_temp: number | null
  mode: NightLightMode
  permanent_temp: number
  day_temp: number; day_time: string
  night_temp: number; night_time: string
}

export type NightLightResult = NightLightState & { restarted: boolean }
