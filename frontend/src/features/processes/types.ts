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
