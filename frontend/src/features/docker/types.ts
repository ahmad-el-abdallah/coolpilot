export type DockerContainer = {
  id: string; name: string; image: string; status: string; state: string
  ports: string[]; created: string; restart_policy: string; labels: Record<string, string>
  project: string; service: string; working_dir: string; oneoff: boolean
}

/** What an action needs to know about a container. */
export type ContainerRef = Pick<DockerContainer, 'id' | 'name'>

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
