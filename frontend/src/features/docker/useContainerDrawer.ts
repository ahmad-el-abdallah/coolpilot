import { useCallback, useEffect, useState } from 'react'
import { api } from '../../shared/api/client'
import { useToast } from '../../shared/hooks'
import type { DockerContainer, DockerContainerDetails, DockerExecResult, DockerLogs } from './types'

export const DRAWER_TABS = ['overview', 'config', 'network', 'storage', 'resources', 'logs', 'exec'] as const
type DrawerTab = (typeof DRAWER_TABS)[number]

/** The container open in the side drawer: its details, logs and the command box. */
export function useContainerDrawer() {
  const toast = useToast()
  const [container, setContainer] = useState<DockerContainer | null>(null)
  const [details, setDetails] = useState<DockerContainerDetails | null>(null)
  const [tab, setTab] = useState<DrawerTab>('overview')
  const [logTail, setLogTail] = useState(100)
  const [logLive, setLogLive] = useState(false)
  const [logs, setLogs] = useState('')
  const [execCmd, setExecCmd] = useState('')
  const [execOutput, setExecOutput] = useState('')

  const loadDetails = async (id: string) => {
    try { setDetails(await api.get<DockerContainerDetails>(`/docker/containers/${id}/details`)) } catch (e) { toast('error', (e as Error).message) }
  }
  const open = (c: DockerContainer) => { setContainer(c); setTab('overview'); loadDetails(c.id) }
  const close = () => { setContainer(null); setDetails(null); setLogs(''); setLogLive(false); setExecOutput('') }

  const loadLogs = useCallback(async () => {
    if (!container) return
    try {
      const d = await api.get<DockerLogs>(`/docker/containers/${container.id}/logs?tail=${logTail}`)
      setLogs(d.logs)
    } catch (e) { toast('error', (e as Error).message); setLogLive(false) }
  }, [container, logTail, toast])

  useEffect(() => {
    if (!logLive || tab !== 'logs') return
    loadLogs()
    const id = setInterval(loadLogs, 2000)
    return () => clearInterval(id)
  }, [logLive, tab, loadLogs])

  const runExec = async () => {
    if (!container || !execCmd.trim()) return
    try {
      const d = await api.post<DockerExecResult>(`/docker/containers/${container.id}/exec`, { cmd: ['sh', '-c', execCmd], tty: true })
      setExecOutput(d.output || `Exit code: ${d.exit_code}`)
    } catch (e) { toast('error', (e as Error).message) }
  }

  return {
    container, details, loadDetails, tab, setTab, open, close,
    logTail, setLogTail, logLive, setLogLive, logs, loadLogs,
    execCmd, setExecCmd, execOutput, runExec,
  }
}
export type ContainerDrawerState = ReturnType<typeof useContainerDrawer>
