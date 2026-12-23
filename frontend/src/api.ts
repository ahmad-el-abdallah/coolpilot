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

export type Fan = { fan: number; label: string; custom: boolean; points: [number, number][] }
export type FansState = {
  available: boolean; fans: Fan[]; presets?: Record<string, [number, number][]>
  mode?: 'default' | 'stability' | 'custom'; controlled_by?: 'default' | 'stability' | 'custom' | 'stability_mode'
  stability_curve?: [number, number][]
}

export type Profile = {
  name: string; builtin: boolean; description?: string; boot: boolean; active: boolean
  settings: Record<string, unknown>; fans?: unknown; fans_preset?: string
}
export type ProfilesState = { profiles: Profile[]; config: { boot_profile?: string | null; active_profile?: string | null; stability_on?: boolean } }

export type DiagStatus = {
  available: boolean; running: boolean; test: string | null; minutes: number | null; started: number | null
  output: string[]; tests: string[]; areas: Record<string, string>
}
export type DiagLog = { name: string; test: string; lines: number; marks: number; first: string | null; last: string | null }
export type Boot = { index: number; boot_id: string; start: number; end: number; ending: 'running' | 'clean' | 'crash' | 'unknown'; minutes: number }

const token =
  document.querySelector<HTMLMetaElement>('meta[name="coolpilot-token"]')?.content ||
  (import.meta.env.VITE_COOLPILOT_TOKEN as string | undefined) ||
  ''

export class ApiError extends Error {}

async function call<T>(method: string, path: string, body?: unknown): Promise<T> {
  const res = await fetch(`/api${path}`, {
    method,
    headers: { 'X-CoolPilot-Token': token, ...(body !== undefined ? { 'Content-Type': 'application/json' } : {}) },
    body: body !== undefined ? JSON.stringify(body) : undefined,
  })
  const data = await res.json().catch(() => ({}))
  if (!res.ok) throw new ApiError((data as { error?: string }).error || `${res.status} ${res.statusText}`)
  return data as T
}

export const api = {
  get: <T,>(path: string) => call<T>('GET', path),
  post: <T,>(path: string, body: unknown = {}) => call<T>('POST', path, body),
  del: <T,>(path: string) => call<T>('DELETE', path),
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

export type HistoryPoint = {
  t: number; cpu: number | null; cpu_max: number | null; gpu: number | null; gpu_max: number | null
  usage: number | null; bat_w: number | null; fan: number | null
  ac: number | null; stab: number | null; n: number
}
export type HistoryData = {
  range: string; bucket: number; from: number; to: number; oldest: number | null
  points: HistoryPoint[]; crashes: { t: number; boot: string; minutes: number }[]
}
export type CrashSummary = {
  seconds?: number; last_ts?: number; gap_to_end?: number | null
  cpu_temp_last?: number | null; cpu_temp_max?: number | null; cpu_usage_avg?: number | null; cpu_mhz_last?: number | null
  gpu_temp_max?: number | null; gpu_state?: string | null; ssd_temp_max?: number | null; ram_temp_max?: number | null
  bat_w_last?: number | null; ac?: boolean; profile?: string | null; stability?: boolean
}
export type CrashEvent = { boot: string; start: number; end: number; minutes: number; recorded: boolean; summary: CrashSummary }
export type BlackboxSample = {
  ts: number; cpu_temp: number | null; cpu_mhz: number | null; cpu_usage: number | null; load1: number | null
  gpu_temp: number | null; gpu_w: number | null; fan1: number | null; fan2: number | null
  bat_w: number | null; ac: number; stability: number
}
export type BlackboxStatus = {
  enabled: boolean; interval: number; running: boolean; error: string | null; db_bytes: number
  last: (BlackboxSample & { profile?: string }) | null; oldest: number | null; samples: number; crashes_kept: number
}

export type FullOnce = {
  available: boolean; active: boolean; since: number | null; until: number | null
  back_to: number | null; percent: number | null; last: { reason: string; at: number } | null
}

export type AlertItem = {
  kind: 'cpu_hot' | 'battery_low' | 'stability_off' | 'crash'
  label: string; help: string; enabled: boolean
  threshold?: number; min?: number; max?: number; unit?: string
}
export type AlertEvent = { id: string; kind: string; ts: number; title: string; body: string; critical: boolean; sent: number | null }
export type AlertsState = { enabled: boolean; items: AlertItem[]; recent: AlertEvent[]; desktops: number; tools: string[] }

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

export type BackupInfo = {
  device: string | null; exported: number | null; this_device: string
  profiles: string[]; stability_items: number; stability_on?: boolean; preferences: string[]; warnings: string[]
}

export type ProcessInfo = {
  pid: number; name: string; rss_kb: number; rss_gb: number; pct_mem: number; cmdline: string
}

export type SwapInfo = {
  total_kb: number; used_kb: number; free_kb: number
  total_gb: number; used_gb: number; free_gb: number; pct_used: number
}

export type ProcessesState = {
  processes: ProcessInfo[]
  swap: SwapInfo
}

export type CleanResult = {
  freed_kb: number; freed_gb: number
  before: Record<string, number>
  after: Record<string, number>
}

export type DockerContainer = {
  id: string; name: string; image: string; status: string; state: string
  ports: string[]; created: string; restart_policy: string; labels: Record<string, string>
  project: string; service: string; working_dir: string; oneoff: boolean
}

export type DockerStats = {
  id: string; name: string; cpu_percent: number; memory_usage_mb: number
  memory_limit_mb: number; memory_percent: number; network_rx_mb: number
  network_tx_mb: number; block_read_mb: number; block_write_mb: number
  pids: number; timestamp: number
}

export type DockerImage = {
  id: string; repo_tags: string[]; size_mb: number; created: string
}

export type DockerNetwork = {
  id: string; name: string; driver: string; scope: string; containers: string[]
}

export type DockerVolume = {
  name: string; driver: string; mountpoint: string; size_mb: number
}

export type DockerContainerDetails = {
  id: string; name: string; image: string; status: string; state: string
  created: string; started_at: string; finished_at: string; exit_code: number
  restart_policy: string; restart_count: number; ports: string[]
  labels: Record<string, string>; env: string[]; cmd: string[]
  entrypoint: string[]; working_dir: string; user: string
  networks: Record<string, { ip: string; gateway: string; mac: string }>
  mounts: { type: string; source: string; destination: string; mode: string; rw: boolean; propagation?: string }[]
  health: { status: string; log: { Start: string; End: string; ExitCode: number; Output: string }[] }
  resources: { cpus: number | null; memory_limit: number; memory_swap_limit: number; cpuset_cpus: string; cpu_shares: number; blkio_weight: number; oom_score_adj: number; oom_kill_disable: boolean }
  hostname: string; domainname: string
}

export type DockerLogs = { logs: string; timestamp: number }
export type DockerExecResult = { output: string; exit_code: number; detach: boolean; exec_id?: string }
export type DockerDaemon = { running: boolean; enabled: boolean; socket_active: boolean; init: string | null }
export type DockerSystemDf = {
  images_size: number; containers_size: number; volumes_size: number; build_cache_size: number
  images?: number; containers?: number; volumes?: number; build_cache?: number; raw?: string
}
export type DockerPruneResult = { ok: boolean; containers_deleted?: string[]; images_deleted?: string[]; space_reclaimed?: number; output?: string }

export type OmegaAgentModel = { path: string; name: string; bytes: number | null; default: boolean; running: boolean }
export type OmegaAgentVariant = 'none' | 'fast' | 'quality' | 'both'
export type OmegaAgentStatus = {
  nvidia: boolean; cuda: boolean; installer: string | null; engine: boolean; app: boolean; model: boolean
  models: OmegaAgentModel[]; default_model: string | null; running_model: string | null
  service: boolean; setup: 'idle' | 'running' | 'ok' | 'failed'; log_tail: string[]
}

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

export type WipeVerdict = 'wiped' | 'cleaned' | 'deleted' | 'blocked'
export type WipeDrive = { mountPoint: string; filesystem: string; media: 'hdd' | 'ssd' | 'flash' | 'memory' | 'unknown'; usb: boolean; encrypted: boolean; trim: boolean }
export type WipeItem = {
  id: number; path: string; scanning?: boolean
  verdict?: WipeVerdict; label?: string; reason?: string; detail?: string; blocked?: boolean; drive?: WipeDrive
  type?: 'file' | 'folder' | 'link' | 'special'
  bytes?: number; files?: number; folders?: number; hidden?: number; hiddenPaths?: string[]; links?: number
  readOnly?: number; otherNames?: number; otherNamesKeepContents?: boolean; openIn?: string[]
  keptCount?: number; kept?: { path: string; detail: string }[]
}
export type WipeResult = {
  id: number; level: WipeVerdict; removed: number; expected: number; complete: boolean; stopped: boolean
  problems: { path: string; state: 'untouched' | 'partly' | 'emptied'; detail: string }[]
  problemCount: number; partly: number; emptied: number
  // What became of a trashed item's record of where it came from: removed with it, kept because the item
  // was, failed (the record changed or couldn't be wiped), or none (it had no record).
  record?: 'removed' | 'kept' | 'failed' | 'none'
  recordLevel?: WipeVerdict // how sure the record's own wipe was
}
export type WipeTrashItem = {
  path: string; name: string; origin: string; deleted: string; where: string
  kind: 'freedesktop' | 'windows'; type: 'file' | 'folder' | 'link' | 'special'; bytes: number
}
export type WipeTrash = { items: WipeTrashItem[]; truncated: boolean }
export type WipeSpaceResult = {
  drive: string; system: boolean; end: 'full' | 'reserve' | 'metadata-low' | 'stopped' | 'failed'
  written: number; freeAfter: number; keptBySystem: number; unwritable: number; error: string
  cleaned: boolean; leftover: string; awake: boolean; reserve: number
}
export type WipeFound = {
  state: 'running' | 'done'; path: string
  files?: { name: string; size: number; state: 'recoverable' | 'partly' | 'wiped' | 'unreadable' | 'unknown' }[]
  total?: number; truncated?: boolean; error?: string
  recoverable?: number; partly?: number; wiped?: number; unreadable?: number; unknown?: number
}
export type WipeStatus = {
  available: boolean; user: string; state: 'review' | 'wiping' | 'done'; job: 'files' | 'space'
  items: WipeItem[]; scanning: number; ready: boolean
  notice: { kind: string; path: string } | null
  progress: { path?: string; bytesDone?: number; bytesTotal?: number; filesDone?: number; filesTotal?: number; speed?: number; elapsed?: number }
  stopping: boolean; results: WipeResult[]; space: WipeSpaceResult | null; error: string | null
  find: WipeFound | null
}
export type WipeDriveEntry = WipeDrive & { folder: string; total: number; free: number; system: boolean; reserve: number }
export type WipeLeftover = { path: string; bytes: number; files: number }
export type WipeBrowse = {
  path: string; parent: string; home: string; truncated: boolean
  entries: { name: string; type: 'file' | 'folder' | 'link' | 'special'; size: number; hidden: boolean }[]
}
