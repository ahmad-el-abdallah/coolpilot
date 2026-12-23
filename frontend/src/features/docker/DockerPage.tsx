import { useCallback, useEffect, useMemo, useState, type ReactNode } from 'react'
import { api } from '../../shared/api/client'
import { usePoll, useToast } from '../../shared/hooks'
import { Button, Card, IconButton, Modal } from '../../shared/components'
import type { ContainerApp } from './containerApps'
import { ContainerDrawer } from './ContainerDrawer'
import { ACTION_DONE } from './containerStatus'
import { ContainersTab } from './ContainersTab'
import { DaemonControls } from './DaemonControls'
import { formatBytes } from './formatBytes'
import { ICONS } from './icons'
import { ImagesTab } from './ImagesTab'
import { NetworksTab } from './NetworksTab'
import { ResourcesTab } from './ResourcesTab'
import { SystemTab, type PruneOptions } from './SystemTab'
import type {
  ContainerRef, DockerContainer, DockerDaemon, DockerImage, DockerNetwork, DockerPruneResult, DockerStats, DockerSystemDf, DockerVolume,
} from './types'
import { useContainerDrawer } from './useContainerDrawer'
import { useContainerList } from './useContainerList'
import { VolumesTab } from './VolumesTab'

type Tab = 'containers' | 'resources' | 'images' | 'networks' | 'volumes' | 'system'
type Confirm = { title: string; body: ReactNode; okLabel: string; onOk: () => void } | null

const TABS: { id: Tab; label: string; icon: ReactNode }[] = [
  { id: 'containers', label: 'Containers', icon: ICONS.containers },
  { id: 'resources', label: 'Resources', icon: ICONS.resources },
  { id: 'images', label: 'Images', icon: ICONS.images },
  { id: 'networks', label: 'Networks', icon: ICONS.networks },
  { id: 'volumes', label: 'Volumes', icon: ICONS.volumes },
  { id: 'system', label: 'System', icon: ICONS.system },
]

// The page holds the state of every tab, so nothing typed or loaded is lost when switching between them.
export function DockerPage() {
  const [activeTab, setActiveTab] = useState<Tab>('containers')
  const drawer = useContainerDrawer()
  const { data: availableData, refresh: refreshAvailable } = usePoll<{ available: boolean }>('/docker/available', 15000)
  const { data: daemon, refresh: refreshDaemon, error: daemonError } = usePoll<DockerDaemon>('/docker/daemon/status', 5000)
  const available = availableData?.available ?? false
  const { data: containersData, refresh: refreshContainers, error: containersError } = usePoll<DockerContainer[]>('/docker/containers', 5000, available)
  // stats are expensive: only poll while something on screen shows them
  const needStats = available && (activeTab === 'resources' || drawer.container !== null)
  const { data: statsData, error: statsError } = usePoll<DockerStats[]>('/docker/stats', 3000, needStats)
  const list = useContainerList(containersData)
  const toast = useToast()

  const [busy, setBusy] = useState<string | null>(null)
  const [refreshing, setRefreshing] = useState(false)
  const [confirm, setConfirm] = useState<Confirm>(null)
  const [history, setHistory] = useState<Record<string, DockerStats[]>>({})
  const [imagesData, setImagesData] = useState<DockerImage[]>([])
  const [networksData, setNetworksData] = useState<DockerNetwork[]>([])
  const [volumesData, setVolumesData] = useState<DockerVolume[]>([])
  const [systemDf, setSystemDf] = useState<DockerSystemDf | null>(null)
  const [pruneOptions, setPruneOptions] = useState<PruneOptions>({ containers: true, images: true, volumes: false, networks: true, builder: true })
  const [newNetworkName, setNewNetworkName] = useState('')
  const [newVolumeName, setNewVolumeName] = useState('')
  const [pullImageName, setPullImageName] = useState('')

  useEffect(() => {
    if (!statsData) return
    setHistory(prev => {
      const next = { ...prev }
      for (const s of statsData) next[s.id] = [...(next[s.id] ?? []).slice(-59), s]
      return next
    })
  }, [statsData])

  const statsMap = useMemo(() => {
    const map: Record<string, DockerStats> = {}
    for (const s of statsData ?? []) map[s.id] = s
    return map
  }, [statsData])

  // ---------------------------------------------------------------- loaders
  const loadImages = useCallback(async () => {
    try { setImagesData(await api.get<DockerImage[]>('/docker/images')) } catch (e) { toast('error', (e as Error).message) }
  }, [toast])
  const loadNetworks = useCallback(async () => {
    try { setNetworksData(await api.get<DockerNetwork[]>('/docker/networks')) } catch (e) { toast('error', (e as Error).message) }
  }, [toast])
  const loadVolumes = useCallback(async () => {
    try { setVolumesData(await api.get<DockerVolume[]>('/docker/volumes')) } catch (e) { toast('error', (e as Error).message) }
  }, [toast])
  const loadSystemDf = useCallback(async () => {
    try { setSystemDf(await api.get<DockerSystemDf>('/docker/system/df')) } catch (e) { toast('error', (e as Error).message) }
  }, [toast])

  useEffect(() => {
    if (!available) return
    if (activeTab === 'images') loadImages()
    else if (activeTab === 'networks') loadNetworks()
    else if (activeTab === 'volumes') loadVolumes()
    else if (activeTab === 'system') loadSystemDf()
  }, [activeTab, available, loadImages, loadNetworks, loadVolumes, loadSystemDf])

  const refreshAll = async () => {
    setRefreshing(true)
    const tabLoad = { images: loadImages, networks: loadNetworks, volumes: loadVolumes, system: loadSystemDf }[activeTab as 'images']
    await Promise.all([refreshDaemon(), refreshAvailable(), refreshContainers(), tabLoad?.(), new Promise(r => setTimeout(r, 400))])
    setRefreshing(false)
  }

  // ---------------------------------------------------------------- actions
  const run = async (key: string, fn: () => Promise<unknown>, okMsg: string, after?: () => void) => {
    setBusy(key)
    try {
      await fn()
      toast('ok', okMsg)
      after?.()
    } catch (e) {
      toast('error', (e as Error).message)
    } finally {
      setBusy(null)
    }
  }

  const afterContainerChange = (id: string) => () => {
    refreshContainers()
    if (drawer.container?.id === id) drawer.loadDetails(id)
  }

  const handleAction = (action: string, c: ContainerRef) => {
    const doIt = () => run(c.id, () =>
      action === 'stop' ? api.post(`/docker/containers/${c.id}/stop`, { timeout: '10' })
        : action === 'remove' ? api.post(`/docker/containers/${c.id}/remove`, { force: true, volumes: true })
          : api.post(`/docker/containers/${c.id}/${action}`),
    `${c.name} ${ACTION_DONE[action] ?? action}`,
    () => {
      if (action === 'remove') { drawer.close(); refreshContainers() } else afterContainerChange(c.id)()
    })
    if (action === 'remove') {
      setConfirm({ title: `Remove ${c.name}?`, body: 'The container and its anonymous volumes are deleted. This cannot be undone.', okLabel: 'Remove', onOk: doIt })
    } else doIt()
  }

  /** Start / restart / stop every applicable container of one app, one after another. */
  const groupAction = (app: ContainerApp, action: 'start' | 'stop' | 'restart') => {
    const targets = app.items.filter(c => action === 'start' ? !['running', 'paused', 'restarting'].includes(c.status) : ['running', 'restarting'].includes(c.status))
    if (!targets.length) return
    const doIt = async () => {
      setBusy(`app:${app.key}`)
      let ok = 0
      const failed: string[] = []
      for (const c of targets) {
        try {
          await api.post(`/docker/containers/${c.id}/${action}`, action === 'stop' ? { timeout: '10' } : {})
          ok++
        } catch (e) { failed.push(`${c.service || c.name}: ${(e as Error).message}`) }
      }
      toast(failed.length ? 'error' : 'ok', failed.length ? `${app.name}: ${ok} ${ACTION_DONE[action]}, ${failed.length} failed — ${failed[0]}` : `${app.name}: ${ok} ${ACTION_DONE[action]}`)
      setBusy(null)
      refreshContainers()
    }
    if (action === 'stop') setConfirm({ title: `Stop ${app.name}?`, body: `${targets.length} running container(s) of this app will be stopped.`, okLabel: 'Stop all', onOk: doIt })
    else doIt()
  }

  const setAutostart = (c: ContainerRef, on: boolean) => setRestartPolicy(c, on ? 'unless-stopped' : 'no')
  const setRestartPolicy = (c: ContainerRef, policy: string) =>
    run(c.id, () => api.post(`/docker/containers/${c.id}/restart-policy`, { policy }),
      policy === 'no' ? `${c.name} will not start automatically` : `${c.name} will start automatically (${policy})`,
      afterContainerChange(c.id))

  const daemonAction = (action: 'start' | 'stop' | 'enable' | 'disable') => {
    const doIt = () => run(`daemon-${action}`, () => api.post(`/docker/daemon/${action}`), {
      start: 'Docker started', stop: 'Docker stopped',
      enable: 'Docker will start at boot', disable: 'Docker will not start at boot',
    }[action], () => { refreshDaemon(); refreshAvailable(); refreshContainers() })
    if (action === 'stop') {
      setConfirm({ title: 'Stop Docker?', body: 'All running containers will be stopped. This does not change whether Docker starts at boot.', okLabel: 'Stop Docker', onOk: doIt })
    } else doIt()
  }

  const updateLimits = (id: string, limits: Record<string, string>) =>
    run('res', () => api.post(`/docker/containers/${id}/update`, limits), 'Resource limits updated', () => { drawer.close(); refreshContainers() })

  const askRemove = (what: string, name: string, fn: () => void) =>
    setConfirm({ title: `Remove ${what} ${name}?`, body: 'This cannot be undone.', okLabel: 'Remove', onOk: fn })

  const pullImage = () => run('pull', () => api.post('/docker/images/pull', { image: pullImageName }), `Pulled ${pullImageName}`, () => { setPullImageName(''); loadImages() })
  const removeImage = (id: string) => askRemove('image', id, () => run(id, () => api.post(`/docker/images/${id}/remove`, { force: true }), 'Image removed', loadImages))
  const createNetwork = () => run('create-net', () => api.post('/docker/networks', { name: newNetworkName, driver: 'bridge' }), `Created network ${newNetworkName}`, () => { setNewNetworkName(''); loadNetworks() })
  const removeNetwork = (n: DockerNetwork) => askRemove('network', n.name, () => run(n.id, () => api.post(`/docker/networks/${n.id}/remove`), 'Network removed', loadNetworks))
  const createVolume = () => run('create-vol', () => api.post('/docker/volumes', { name: newVolumeName, driver: 'local' }), `Created volume ${newVolumeName}`, () => { setNewVolumeName(''); loadVolumes() })
  const removeVolume = (name: string) => askRemove('volume', name, () => run(name, () => api.post(`/docker/volumes/${name}/remove`, { force: true }), 'Volume removed', loadVolumes))

  const runPrune = () => setConfirm({
    title: 'Prune unused resources?', okLabel: 'Prune',
    body: 'Removes the selected unused resources. Volumes are only removed if ticked.',
    onOk: async () => {
      setBusy('prune')
      try {
        const d = await api.post<DockerPruneResult>('/docker/system/prune', pruneOptions)
        toast('ok', `Pruned — ${formatBytes(d.space_reclaimed)} reclaimed`)
        refreshContainers(); loadImages(); loadNetworks(); loadVolumes(); loadSystemDf()
      } catch (e) { toast('error', (e as Error).message) } finally { setBusy(null) }
    },
  })

  // ---------------------------------------------------------------- render
  const confirmModal = confirm && (
    <Modal title={confirm.title} onClose={() => setConfirm(null)} actions={
      <div className="row end">
        <Button kind="ghost" onClick={() => setConfirm(null)}>Cancel</Button>
        <Button kind="danger" onClick={() => { const f = confirm.onOk; setConfirm(null); f() }}>{confirm.okLabel}</Button>
      </div>
    }>{confirm.body}</Modal>
  )

  if (daemonError && daemon === null) {
    return <div className="page"><Card title="Docker" subtitle="Could not read the Docker daemon status"><div className="banner bad">{daemonError}</div><p className="muted small" style={{ marginTop: 12 }}>Check that CoolPilot can run <code>systemctl</code>, then press Refresh.</p><Button icon={ICONS.refresh} onClick={refreshDaemon}>Retry</Button></Card></div>
  }

  if (availableData === null || daemon === null) {
    return <div className="page"><Card title="Docker" subtitle="Checking Docker…"><p className="muted">Loading…</p></Card></div>
  }

  if (!available) {
    return (
      <div className="page">
        <Card title="Docker" subtitle={daemon.running ? 'The daemon is up but not answering yet' : 'The Docker daemon is not running'}>
          <DaemonControls daemon={daemon} busy={busy} onAction={daemonAction} />
          <p className="muted small" style={{ marginTop: 12 }}>
            {daemon.init ? 'Start Docker to manage containers here. If it is not installed, install it from your package manager first.' : 'No supported init system (systemd/OpenRC) was found.'}
          </p>
        </Card>
        {confirmModal}
      </div>
    )
  }

  const connError = containersError || (needStats ? statsError : null)

  return (
    <div className="page">
      {connError && <div className="banner bad">Lost contact with the backend — retrying… <span className="muted small">({connError})</span></div>}

      <div className="docker-toolbar">
        <div className="segmented tabs" role="tablist">
          {TABS.map(t => (
            <button key={t.id} type="button" role="tab" aria-selected={activeTab === t.id} className={activeTab === t.id ? 'active' : ''} onClick={() => setActiveTab(t.id)}>
              <span className="seg-icon">{t.icon}</span>{t.label}
            </button>
          ))}
        </div>
        <span className="spacer" />
        <DaemonControls daemon={daemon} busy={busy} onAction={daemonAction} />
        <IconButton kind="default" label="Refresh" icon={<span className={refreshing ? 'spin' : ''}>{ICONS.refresh}</span>} onClick={refreshAll} disabled={refreshing} />
      </div>

      {activeTab === 'containers' && (
        <ContainersTab containersData={containersData} list={list} busy={busy} openDetail={drawer.open}
          handleAction={handleAction} setAutostart={setAutostart} groupAction={groupAction} />
      )}
      {activeTab === 'resources' && (
        <ResourcesTab containersData={containersData} allApps={list.allApps} statsMap={statsMap} history={history} />
      )}
      {activeTab === 'images' && (
        <ImagesTab items={imagesData} busy={busy} newName={pullImageName} setNewName={setPullImageName} onCreate={pullImage} onRemove={removeImage} />
      )}
      {activeTab === 'networks' && (
        <NetworksTab items={networksData} busy={busy} newName={newNetworkName} setNewName={setNewNetworkName} onCreate={createNetwork} onRemove={removeNetwork} />
      )}
      {activeTab === 'volumes' && (
        <VolumesTab items={volumesData} busy={busy} newName={newVolumeName} setNewName={setNewVolumeName} onCreate={createVolume} onRemove={removeVolume} />
      )}
      {activeTab === 'system' && (
        <SystemTab systemDf={systemDf} busy={busy} pruneOptions={pruneOptions} setPruneOptions={setPruneOptions} onPrune={runPrune} />
      )}

      <ContainerDrawer drawer={drawer} busy={busy} handleAction={handleAction} setAutostart={setAutostart}
        setRestartPolicy={setRestartPolicy} updateLimits={updateLimits} />
      {confirmModal}
    </div>
  )
}
