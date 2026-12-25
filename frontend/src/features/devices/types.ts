export type PointerSide = { available: boolean; value: number | null; min: number; max: number }
export type PointerState = { desktop: string | null; touchpad: PointerSide; mouse: PointerSide }
export type HyprInputLua = { available: boolean; content: string | null; path: string | null; backup?: string | null }
export type KeyboardRgbMode = 'static' | 'breathing' | 'color_cycle' | 'strobe'
export type KeyboardRgbState = { available: boolean; mode: KeyboardRgbMode; rgb: [number, number, number]; speed: number }

/** One connected display. x and y are in scaled pixels, except on X11 (`scaled` below). */
export type MonitorInfo = {
  name: string; number: number; label: string; description: string | null; internal: boolean
  width: number; height: number; refresh_rate: number | null
  x: number; y: number; scale: number; transform: number
  primary: boolean; focused: boolean; disabled: boolean; mirror_of: string | null
  mode: string | null; available_modes: string[]
  /** the scales that divide each resolution into whole pixels, by "1920x1080" */
  scales: Record<string, number[]>
}

export type MonitorsState = {
  available: boolean; monitors: MonitorInfo[]
  desktop?: string; scaled?: boolean
  /** seconds left before the last change is undone, unless it's kept */
  confirm_seconds?: number | null
}

/** What /monitors/arrange takes: anything left out stays as it is. */
export type MonitorChange = { name: string } & Partial<Pick<MonitorInfo, 'x' | 'y' | 'scale' | 'transform' | 'primary' | 'mirror_of'>
  & { enabled: boolean; mode: string }>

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
