export type VibeStatus = {
  folder: string; folder_exists: boolean; folder_icon: boolean; file_managers: string[]
  git: boolean; gh: boolean; account: string | null; source: boolean
  app: { command: string; version: string; bytes: number } | null
  setup: 'idle' | 'running' | 'ok' | 'failed'; log_tail: string[]
}
