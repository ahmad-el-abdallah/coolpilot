export type OmoAgentModel = { path: string; name: string; bytes: number | null; default: boolean; running: boolean }
export type OmoAgentVariant = 'none' | 'fast' | 'quality' | 'both'

export type OmoAgentStatus = {
  nvidia: boolean; cuda: boolean; installer: string | null; engine: boolean; app: boolean; model: boolean
  models: OmoAgentModel[]; default_model: string | null; running_model: string | null
  service: boolean; setup: 'idle' | 'running' | 'ok' | 'failed'; log_tail: string[]
}
