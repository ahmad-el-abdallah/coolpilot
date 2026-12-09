import { useCallback, useEffect, useMemo, useState, type ReactNode } from 'react'
import {
  api,
  type DockerContainer, type DockerContainerDetails, type DockerDaemon, type DockerExecResult,
  type DockerImage, type DockerLogs, type DockerNetwork, type DockerPruneResult, type DockerStats,
  type DockerSystemDf, type DockerVolume,
} from '../api'
import { Badge, Button, Card, IconButton, Input, Modal, Segmented, Select, Sparkline, Stat, Toggle } from '../components/ui'
import { fmt, usePoll, useToast } from '../hooks'

// ---------------------------------------------------------------- icons
// One consistent set: 24px grid, 1.8 stroke, round caps, currentColor.
const Svg = ({ children }: { children: ReactNode }) => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" fill="none" stroke="currentColor" strokeWidth="1.8"
    strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">{children}</svg>
)
const I = {
  containers: <Svg><path d="M12 3 3.5 7.5v9L12 21l8.5-4.5v-9L12 3z" /><path d="M3.5 7.5 12 12l8.5-4.5M12 12v9" /></Svg>,
  resources: <Svg><path d="M3 20h18" /><rect x="5" y="11" width="3.5" height="7" rx="1" /><rect x="10.25" y="6" width="3.5" height="12" rx="1" /><rect x="15.5" y="13" width="3.5" height="5" rx="1" /></Svg>,
  images: <Svg><rect x="3" y="4" width="18" height="16" rx="2.5" /><circle cx="9" cy="10" r="1.7" /><path d="m21 16-5-5-8 8" /></Svg>,
  networks: <Svg><circle cx="12" cy="5.5" r="2.5" /><circle cx="5.5" cy="18" r="2.5" /><circle cx="18.5" cy="18" r="2.5" /><path d="M12 8v4m0 0-5.2 3.8M12 12l5.2 3.8" /></Svg>,
  volumes: <Svg><ellipse cx="12" cy="6" rx="8" ry="3" /><path d="M4 6v6c0 1.7 3.6 3 8 3s8-1.3 8-3V6" /><path d="M4 12v6c0 1.7 3.6 3 8 3s8-1.3 8-3v-6" /></Svg>,
  system: <Svg><circle cx="12" cy="12" r="3" /><path d="M12 2.5v3M12 18.5v3M2.5 12h3M18.5 12h3M5.3 5.3l2.1 2.1M16.6 16.6l2.1 2.1M18.7 5.3l-2.1 2.1M7.4 16.6l-2.1 2.1" /></Svg>,
  refresh: <Svg><path d="M20 11a8 8 0 0 0-14.3-4.5L4 8.5" /><path d="M4 4v4.5h4.5" /><path d="M4 13a8 8 0 0 0 14.3 4.5L20 15.5" /><path d="M20 20v-4.5h-4.5" /></Svg>,
  play: <Svg><path d="M7 4.5v15l12-7.5-12-7.5z" fill="currentColor" /></Svg>,
  stop: <Svg><rect x="6" y="6" width="12" height="12" rx="2" fill="currentColor" /></Svg>,
  pause: <Svg><rect x="6.5" y="5" width="3.8" height="14" rx="1" fill="currentColor" /><rect x="13.7" y="5" width="3.8" height="14" rx="1" fill="currentColor" /></Svg>,
  restart: <Svg><path d="M20 12a8 8 0 1 1-2.6-5.9" /><path d="M20 4v5h-5" /></Svg>,
  trash: <Svg><path d="M4 7h16M10 11v6M14 11v6M6 7l1 12.5a1.5 1.5 0 0 0 1.5 1.4h7a1.5 1.5 0 0 0 1.5-1.4L18 7M9 7V4.5h6V7" /></Svg>,
  close: <Svg><path d="M6 6l12 12M18 6 6 18" /></Svg>,
  up: <Svg><path d="m6 14 6-6 6 6" /></Svg>,
  down: <Svg><path d="m6 10 6 6 6-6" /></Svg>,
  chevron: <Svg><path d="m9 6 6 6-6 6" /></Svg>,
  power: <Svg><path d="M12 3v9" /><path d="M6.4 6.9a8 8 0 1 0 11.2 0" /></Svg>,
}

const STATUS_COLOR: Record<string, 'good' | 'warn' | 'bad' | 'info'> = {
  running: 'good', restarting: 'warn', paused: 'info', exited: 'bad', dead: 'bad', created: 'info',
}
const PAST: Record<string, string> = {
  start: 'started', stop: 'stopped', restart: 'restarted', pause: 'paused',
  unpause: 'resumed', kill: 'killed', remove: 'removed',
}

type Tab = 'containers' | 'resources' | 'images' | 'networks' | 'volumes' | 'system'
type DetailTab = 'overview' | 'config' | 'network' | 'storage' | 'resources' | 'logs' | 'exec'
type Ref = Pick<DockerContainer, 'id' | 'name'>
type Confirm = { title: string; body: ReactNode; okLabel: string; onOk: () => void } | null

const TABS: { id: Tab; label: string; icon: ReactNode }[] = [
  { id: 'containers', label: 'Containers', icon: I.containers },
  { id: 'resources', label: 'Resources', icon: I.resources },
  { id: 'images', label: 'Images', icon: I.images },
  { id: 'networks', label: 'Networks', icon: I.networks },
  { id: 'volumes', label: 'Volumes', icon: I.volumes },
  { id: 'system', label: 'System', icon: I.system },
]

const bytes = (n?: number) => {
  if (!n) return '0 B'
  const u = ['B', 'KB', 'MB', 'GB', 'TB']
  const i = Math.min(Math.floor(Math.log(n) / Math.log(1024)), u.length - 1)
  return `${(n / 1024 ** i).toFixed(i ? 1 : 0)} ${u[i]}`
}

const qs = (params: Record<string, string | number | boolean | undefined>) => {
  const p = new URLSearchParams()
  for (const [k, v] of Object.entries(params)) if (v !== undefined && v !== '') p.append(k, String(v))
  const s = p.toString()
  return s ? '?' + s : ''
}

// ---------------------------------------------------------------- grouping by app
type App = { key: string; name: string; dir: string; items: DockerContainer[]; running: number; restarting: number }
const STANDALONE = '__standalone__'

/** One group per Docker Compose project ("app"); containers without one go to "Standalone". */
function groupByApp(list: DockerContainer[]): App[] {
  const map = new Map<string, App>()
  for (const c of list) {
    const key = c.project || STANDALONE
    let g = map.get(key)
    if (!g) { g = { key, name: c.project || 'Standalone', dir: c.working_dir || '', items: [], running: 0, restarting: 0 }; map.set(key, g) }
    g.items.push(c)
    if (c.status === 'running') g.running++
    if (c.status === 'restarting') g.restarting++
  }
  const label = (c: DockerContainer) => c.service || c.name
  for (const g of map.values()) {
    g.items.sort((a, b) => Number(b.status === 'running') - Number(a.status === 'running') || label(a).localeCompare(label(b)))
  }
  return [...map.values()].sort((a, b) =>
    Number(a.key === STANDALONE) - Number(b.key === STANDALONE) ||
    Number(b.running > 0) - Number(a.running > 0) || a.name.localeCompare(b.name))
}

const lsGet = <T,>(k: string, d: T): T => { try { const v = localStorage.getItem(k); return v ? JSON.parse(v) as T : d } catch { return d } }
const lsSet = (k: string, v: unknown) => { try { localStorage.setItem(k, JSON.stringify(v)) } catch { /* storage unavailable */ } }

// ---------------------------------------------------------------- daemon controls
/** Start/Stop act now; "Start at boot" is a separate, persistent switch. */
function DaemonControls({ daemon, busy, onAction }: {
  daemon: DockerDaemon | null; busy: string | null; onAction: (a: 'start' | 'stop' | 'enable' | 'disable') => void
}) {
  const running = daemon?.running ?? false
  const enabled = daemon?.enabled ?? false
  const loading = daemon === null
  const working = busy?.startsWith('daemon') ?? false
  return (
    <div className="daemon-panel">
      <div className="daemon-block">
        <span className="daemon-label">Now</span>
        <Badge tone={loading ? 'info' : running ? 'good' : 'bad'}>{loading ? '…' : running ? 'Running' : 'Stopped'}</Badge>
        <div className="btn-pair">
          <Button size="sm" kind="primary" icon={I.play} onClick={() => onAction('start')} disabled={loading || running || working} title="Start Docker now">Start</Button>
          <Button size="sm" kind="ghost" icon={I.stop} onClick={() => onAction('stop')} disabled={loading || !running || working} title="Stop Docker now">Stop</Button>
        </div>
      </div>
      <div className="daemon-block">
        <span className="daemon-label">On boot</span>
        <Toggle checked={enabled} disabled={loading || working} label="Start Docker at boot"
          onChange={v => onAction(v ? 'enable' : 'disable')} />
        <span className="muted small">{enabled ? 'Starts at boot' : 'Manual start'}</span>
      </div>
    </div>
  )
}

export function Docker() {
  const [activeTab, setActiveTab] = useState<Tab>('containers')
  const [selectedContainer, setSelectedContainer] = useState<DockerContainer | null>(null)
  const { data: availableData, refresh: refreshAvailable } = usePoll<{ available: boolean }>('/docker/available', 15000)
  const { data: daemon, refresh: refreshDaemon, error: daemonError } = usePoll<DockerDaemon>('/docker/daemon/status', 5000)
  const available = availableData?.available ?? false
  const { data: containersData, refresh: refreshContainers, error: containersError } = usePoll<DockerContainer[]>('/docker/containers', 5000, available)
  // stats are expensive: only poll while something on screen shows them
  const needStats = available && (activeTab === 'resources' || selectedContainer !== null)
  const { data: statsData, error: statsError } = usePoll<DockerStats[]>('/docker/stats', 3000, needStats)
  const toast = useToast()

  const [busy, setBusy] = useState<string | null>(null)
  const [refreshing, setRefreshing] = useState(false)
  const [confirm, setConfirm] = useState<Confirm>(null)
  const [filter, setFilter] = useState('')
  const [sortKey, setSortKey] = useState<keyof DockerContainer>('name')
  const [sortDesc, setSortDesc] = useState(false)
  const [view, setViewState] = useState<'apps' | 'all'>(() => lsGet('docker.view', 'apps'))
  const [collapsed, setCollapsed] = useState<Record<string, boolean>>(() => lsGet('docker.collapsed', {}))
  const [detailData, setDetailData] = useState<DockerContainerDetails | null>(null)
  const [activeDetailTab, setActiveDetailTab] = useState<DetailTab>('overview')
  const [history, setHistory] = useState<Record<string, DockerStats[]>>({})
  const [logTail, setLogTail] = useState(100)
  const [logLive, setLogLive] = useState(false)
  const [logData, setLogData] = useState('')
  const [execCmd, setExecCmd] = useState('')
  const [execOutput, setExecOutput] = useState('')
  const [imagesData, setImagesData] = useState<DockerImage[]>([])
  const [networksData, setNetworksData] = useState<DockerNetwork[]>([])
  const [volumesData, setVolumesData] = useState<DockerVolume[]>([])
  const [systemDf, setSystemDf] = useState<DockerSystemDf | null>(null)
  const [pruneOptions, setPruneOptions] = useState({ containers: true, images: true, volumes: false, networks: true, builder: true })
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

  const sorted = useMemo(() => {
    let items = containersData ?? []
    if (filter) {
      const f = filter.toLowerCase()
      items = items.filter(c => c.name.toLowerCase().includes(f) || c.image.toLowerCase().includes(f) || c.status.toLowerCase().includes(f))
    }
    const key = (c: DockerContainer) => String(c[sortKey] ?? '')
    return [...items].sort((a, b) => (sortDesc ? -1 : 1) * key(a).localeCompare(key(b)))
  }, [containersData, filter, sortKey, sortDesc])

  const filtered = useMemo(() => {
    const f = filter.toLowerCase()
    return (containersData ?? []).filter(c => !f || [c.name, c.image, c.status, c.project, c.service].some(x => (x || '').toLowerCase().includes(f)))
  }, [containersData, filter])
  const apps = useMemo(() => groupByApp(filtered), [filtered])
  const allApps = useMemo(() => groupByApp(containersData ?? []), [containersData])
  const setView = (v: 'apps' | 'all') => { setViewState(v); lsSet('docker.view', v) }
  const toggleGroup = (key: string) => setCollapsed(c => { const n = { ...c, [key]: !c[key] }; lsSet('docker.collapsed', n); return n })

  const sortBy = (key: keyof DockerContainer) => {
    if (sortKey === key) setSortDesc(d => !d)
    else { setSortKey(key); setSortDesc(false) }
  }
  const th = (key: keyof DockerContainer, label: string) => (
    <th className="sortable" onClick={() => sortBy(key)}>
      {label}{sortKey === key && <span className="sort-ind">{sortDesc ? I.down : I.up}</span>}
    </th>
  )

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

  const loadDetails = async (id: string) => {
    try { setDetailData(await api.get<DockerContainerDetails>(`/docker/containers/${id}/details`)) } catch (e) { toast('error', (e as Error).message) }
  }

  const afterContainerChange = (id: string) => () => {
    refreshContainers()
    if (selectedContainer?.id === id) loadDetails(id)
  }

  const handleAction = (action: string, c: Ref) => {
    const doIt = () => run(c.id, () =>
      action === 'stop' ? api.post(`/docker/containers/${c.id}/stop`, { timeout: '10' })
        : action === 'remove' ? api.post(`/docker/containers/${c.id}/remove`, { force: true, volumes: true })
          : api.post(`/docker/containers/${c.id}/${action}`),
    `${c.name} ${PAST[action] ?? action}`,
    () => {
      if (action === 'remove') { closeDetail(); refreshContainers() } else afterContainerChange(c.id)()
    })
    if (action === 'remove') {
      setConfirm({ title: `Remove ${c.name}?`, body: 'The container and its anonymous volumes are deleted. This cannot be undone.', okLabel: 'Remove', onOk: doIt })
    } else doIt()
  }

  /** Start / restart / stop every applicable container of one app, one after another. */
  const groupAction = (app: App, action: 'start' | 'stop' | 'restart') => {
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
      toast(failed.length ? 'error' : 'ok', failed.length ? `${app.name}: ${ok} ${PAST[action]}, ${failed.length} failed — ${failed[0]}` : `${app.name}: ${ok} ${PAST[action]}`)
      setBusy(null)
      refreshContainers()
    }
    if (action === 'stop') setConfirm({ title: `Stop ${app.name}?`, body: `${targets.length} running container(s) of this app will be stopped.`, okLabel: 'Stop all', onOk: doIt })
    else doIt()
  }

  const setAutostart = (c: Ref, on: boolean) => setRestartPolicy(c, on ? 'unless-stopped' : 'no')
  const setRestartPolicy = (c: Ref, policy: string) =>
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

  const openDetail = (c: DockerContainer) => { setSelectedContainer(c); setActiveDetailTab('overview'); loadDetails(c.id) }
  function closeDetail() { setSelectedContainer(null); setDetailData(null); setLogData(''); setLogLive(false); setExecOutput('') }

  const loadLogs = useCallback(async () => {
    if (!selectedContainer) return
    try {
      const d = await api.get<DockerLogs>(`/docker/containers/${selectedContainer.id}/logs` + qs({ tail: logTail }))
      setLogData(d.logs)
    } catch (e) { toast('error', (e as Error).message); setLogLive(false) }
  }, [selectedContainer, logTail, toast])

  useEffect(() => {
    if (!logLive || activeDetailTab !== 'logs') return
    loadLogs()
    const id = setInterval(loadLogs, 2000)
    return () => clearInterval(id)
  }, [logLive, activeDetailTab, loadLogs])

  const runExec = async () => {
    if (!selectedContainer || !execCmd.trim()) return
    try {
      const d = await api.post<DockerExecResult>(`/docker/containers/${selectedContainer.id}/exec`, { cmd: ['sh', '-c', execCmd], tty: true })
      setExecOutput(d.output || `Exit code: ${d.exit_code}`)
    } catch (e) { toast('error', (e as Error).message) }
  }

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
        toast('ok', `Pruned — ${bytes(d.space_reclaimed)} reclaimed`)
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
    return <div className="page"><Card title="Docker" subtitle="Could not read the Docker daemon status"><div className="banner bad">{daemonError}</div><p className="muted small" style={{ marginTop: 12 }}>Check that CoolPilot can run <code>systemctl</code>, then press Refresh.</p><Button icon={I.refresh} onClick={refreshDaemon}>Retry</Button></Card></div>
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
        <IconButton kind="default" label="Refresh" icon={<span className={refreshing ? 'spin' : ''}>{I.refresh}</span>} onClick={refreshAll} disabled={refreshing} />
      </div>

      {activeTab === 'containers' && (
        <Card title="Containers" subtitle={`${apps.length} app(s) · ${containersData?.length ?? 0} container(s) · ${(containersData ?? []).filter(c => c.status === 'running').length} running`}
          actions={<>
            <Segmented value={view} options={['apps', 'all'] as const} labels={{ apps: 'By app', all: 'All' }} onChange={setView} />
            <input type="search" className="filter" placeholder="Filter app, service, image, status…" value={filter} onChange={e => setFilter(e.target.value)} />
          </>}>
          {view === 'apps' ? (
            <div className="app-list">
              {apps.map(app => (
                <AppGroup key={app.key} app={app} open={!!filter || !collapsed[app.key]} busy={busy} onToggle={() => toggleGroup(app.key)}
                  onOpen={openDetail} onAction={handleAction} onAutostart={setAutostart} onGroupAction={groupAction} />
              ))}
              {apps.length === 0 && <p className="empty">{filter ? 'No containers match the filter' : 'No containers yet'}</p>}
            </div>
          ) : (
          <div className="table-wrap">
            <table className="data-table">
              <thead>
                <tr>
                  {th('name', 'Name')}{th('image', 'Image')}{th('status', 'Status')}{th('ports', 'Ports')}{th('created', 'Created')}
                  <th title="Restart this container automatically when Docker starts (e.g. at boot)">Auto-start</th>
                  <th className="right">Actions</th>
                </tr>
              </thead>
              <tbody>
                {sorted.map(c => {
                  const b = busy === c.id
                  return (
                    <tr key={c.id} onClick={() => openDetail(c)} className="clickable">
                      <td><b>{c.name}</b></td>
                      <td className="mono ellipsis">{c.image}</td>
                      <td><Badge tone={STATUS_COLOR[c.status] ?? 'info'}>{c.status}</Badge></td>
                      <td className="mono ellipsis">{c.ports.join(', ') || '—'}</td>
                      <td className="mono">{c.created}</td>
                      <td onClick={e => e.stopPropagation()}>
                        <Toggle checked={c.restart_policy !== 'no'} disabled={b} label={`Auto-start ${c.name}`} onChange={v => setAutostart(c, v)} />
                      </td>
                      <td onClick={e => e.stopPropagation()}>
                        <ContainerActions c={c} busy={b} onAction={handleAction} />
                      </td>
                    </tr>
                  )
                })}
                {sorted.length === 0 && <tr><td colSpan={7} className="empty">{filter ? 'No containers match the filter' : 'No containers yet'}</td></tr>}
              </tbody>
            </table>
          </div>
          )}
        </Card>
      )}

      {activeTab === 'resources' && (
        <Card title="Resource usage" subtitle="Live stats, updated every 3 s">
          {!containersData?.length ? <p className="empty">No containers</p> : (
            <>
              <div className="table-wrap">
                <table className="data-table">
                  <thead><tr><th>Container</th><th className="right">CPU</th><th className="right">Memory</th><th className="right">Mem %</th><th className="right">Net ↓ / ↑ (MB)</th><th className="right">Disk ↓ / ↑ (MB)</th><th className="right">PIDs</th></tr></thead>
                  <tbody>
                    {allApps.map(app => {
                      const live = app.items.map(c => statsMap[c.id]).filter(Boolean)
                      const cpu = live.reduce((t, x) => t + x.cpu_percent, 0)
                      const mem = live.reduce((t, x) => t + x.memory_usage_mb, 0)
                      return [
                        <tr key={`g-${app.key}`} className="group-row">
                          <td><b>{app.name}</b> <span className="muted small">{app.running}/{app.items.length} running</span></td>
                          <td className="mono right">{live.length ? `${cpu.toFixed(1)}%` : '—'}</td>
                          <td className="mono right">{live.length ? fmt.mem(mem) : '—'}</td>
                          <td colSpan={4} />
                        </tr>,
                        ...app.items.map(c => {
                          const s = statsMap[c.id]
                          const label = <span className="indent">{c.service || c.name}</span>
                          if (!s) return <tr key={c.id}><td>{label}</td><td colSpan={6} className="muted">{c.status === 'running' ? 'Waiting for stats…' : 'Not running'}</td></tr>
                          return (
                            <tr key={c.id}>
                              <td>{label}</td>
                              <td className="mono right">{s.cpu_percent.toFixed(1)}%</td>
                              <td className="mono right">{fmt.mem(s.memory_usage_mb)} / {fmt.mem(s.memory_limit_mb)}</td>
                              <td className="mono right">{s.memory_percent.toFixed(1)}%</td>
                              <td className="mono right">{s.network_rx_mb.toFixed(1)} / {s.network_tx_mb.toFixed(1)}</td>
                              <td className="mono right">{s.block_read_mb.toFixed(1)} / {s.block_write_mb.toFixed(1)}</td>
                              <td className="mono right">{s.pids}</td>
                            </tr>
                          )
                        }),
                      ]
                    })}
                  </tbody>
                </table>
              </div>
              {allApps.filter(app => app.items.some(c => statsMap[c.id])).map(app => (
                <div key={app.key} className="spark-group">
                  <h4 className="group-title">{app.name}</h4>
                  <div className="grid4">
                    {app.items.filter(c => statsMap[c.id]).map(c => {
                      const s = statsMap[c.id]
                      const h = history[c.id] ?? []
                      return (
                        <Card key={c.id} title={c.service || c.name} subtitle={`${s.cpu_percent.toFixed(1)}% CPU · ${s.memory_percent.toFixed(1)}% memory`}>
                          <div className="spark-pair">
                            <div><span className="muted small">CPU</span><Sparkline values={h.map(x => x.cpu_percent)} max={100} color="var(--orange)" /></div>
                            <div><span className="muted small">Memory</span><Sparkline values={h.map(x => x.memory_percent)} max={100} color="var(--blue)" /></div>
                          </div>
                        </Card>
                      )
                    })}
                  </div>
                </div>
              ))}
            </>
          )}
        </Card>
      )}

      {activeTab === 'images' && (
        <Card title="Images" subtitle={`${imagesData.length} image(s)`}>
          <div className="form-row">
            <Input value={pullImageName} onChange={e => setPullImageName(e.target.value)} placeholder="Image to pull, e.g. nginx:alpine" style={{ flex: 1, maxWidth: 400 }} />
            <Button kind="primary" onClick={pullImage} disabled={busy === 'pull' || !pullImageName.trim()}>{busy === 'pull' ? 'Pulling…' : 'Pull image'}</Button>
          </div>
          <div className="table-wrap">
            <table className="data-table">
              <thead><tr><th>Repository:Tag</th><th>ID</th><th className="right">Size</th><th>Created</th><th className="right">Actions</th></tr></thead>
              <tbody>
                {imagesData.map((img, i) => (
                  <tr key={img.id + i}>
                    <td className="mono">{img.repo_tags.join(', ')}</td><td className="mono">{img.id}</td>
                    <td className="mono right">{fmt.mem(img.size_mb)}</td><td className="mono">{img.created}</td>
                    <td className="right"><IconButton kind="danger" label="Remove image" icon={I.trash} onClick={() => removeImage(img.id)} disabled={busy === img.id} /></td>
                  </tr>
                ))}
                {imagesData.length === 0 && <tr><td colSpan={5} className="empty">No images</td></tr>}
              </tbody>
            </table>
          </div>
        </Card>
      )}

      {activeTab === 'networks' && (
        <Card title="Networks" subtitle={`${networksData.length} network(s)`}>
          <div className="form-row">
            <Input value={newNetworkName} onChange={e => setNewNetworkName(e.target.value)} placeholder="New network name" style={{ maxWidth: 300 }} />
            <Button kind="primary" onClick={createNetwork} disabled={busy === 'create-net' || !newNetworkName.trim()}>{busy === 'create-net' ? 'Creating…' : 'Create network'}</Button>
          </div>
          <div className="table-wrap">
            <table className="data-table">
              <thead><tr><th>Name</th><th>ID</th><th>Driver</th><th>Scope</th><th className="right">Containers</th><th className="right">Actions</th></tr></thead>
              <tbody>
                {networksData.map(n => (
                  <tr key={n.id}>
                    <td><b>{n.name}</b></td><td className="mono">{n.id}</td><td className="mono">{n.driver}</td><td className="mono">{n.scope}</td>
                    <td className="mono right">{n.containers.length}</td>
                    <td className="right">{['bridge', 'host', 'none'].includes(n.name) ? <span className="muted small">built-in</span> :
                      <IconButton kind="danger" label="Remove network" icon={I.trash} onClick={() => removeNetwork(n)} disabled={busy === n.id} />}</td>
                  </tr>
                ))}
                {networksData.length === 0 && <tr><td colSpan={6} className="empty">No networks</td></tr>}
              </tbody>
            </table>
          </div>
        </Card>
      )}

      {activeTab === 'volumes' && (
        <Card title="Volumes" subtitle={`${volumesData.length} volume(s)`}>
          <div className="form-row">
            <Input value={newVolumeName} onChange={e => setNewVolumeName(e.target.value)} placeholder="New volume name" style={{ maxWidth: 300 }} />
            <Button kind="primary" onClick={createVolume} disabled={busy === 'create-vol' || !newVolumeName.trim()}>{busy === 'create-vol' ? 'Creating…' : 'Create volume'}</Button>
          </div>
          <div className="table-wrap">
            <table className="data-table">
              <thead><tr><th>Name</th><th>Driver</th><th>Mountpoint</th><th className="right">Size</th><th className="right">Actions</th></tr></thead>
              <tbody>
                {volumesData.map(v => (
                  <tr key={v.name}>
                    <td><b>{v.name.length > 24 ? v.name.slice(0, 12) + '…' : v.name}</b></td><td className="mono">{v.driver}</td>
                    <td className="mono ellipsis">{v.mountpoint}</td><td className="mono right">{v.size_mb ? fmt.mem(v.size_mb) : '—'}</td>
                    <td className="right"><IconButton kind="danger" label="Remove volume" icon={I.trash} onClick={() => removeVolume(v.name)} disabled={busy === v.name} /></td>
                  </tr>
                ))}
                {volumesData.length === 0 && <tr><td colSpan={5} className="empty">No volumes</td></tr>}
              </tbody>
            </table>
          </div>
        </Card>
      )}

      {activeTab === 'system' && (
        <>
          <div className="grid4">
            <Card title="Images"><Stat label="Disk used" value={bytes(systemDf?.images_size)} sub={systemDf?.images != null ? `${systemDf.images} image(s)` : undefined} /></Card>
            <Card title="Containers"><Stat label="Writable layers" value={bytes(systemDf?.containers_size)} sub={systemDf?.containers != null ? `${systemDf.containers} container(s)` : undefined} /></Card>
            <Card title="Volumes"><Stat label="Disk used" value={bytes(systemDf?.volumes_size)} sub={systemDf?.volumes != null ? `${systemDf.volumes} volume(s)` : undefined} /></Card>
            <Card title="Build cache"><Stat label="Disk used" value={bytes(systemDf?.build_cache_size)} sub={systemDf?.build_cache != null ? `${systemDf.build_cache} entr${systemDf.build_cache === 1 ? 'y' : 'ies'}` : undefined} /></Card>
          </div>
          <Card title="Clean up" subtitle="Remove unused Docker data to free disk space">
            <div className="check-row">
              {(['containers', 'images', 'networks', 'volumes', 'builder'] as const).map(k => (
                <label key={k} className="inline check">
                  <input type="checkbox" checked={pruneOptions[k]} onChange={e => setPruneOptions(p => ({ ...p, [k]: e.target.checked }))} />
                  {{ containers: 'Stopped containers', images: 'Unused images', networks: 'Unused networks', volumes: 'Unused volumes', builder: 'Build cache' }[k]}
                </label>
              ))}
            </div>
            <Button kind="danger" icon={I.trash} onClick={runPrune} disabled={busy === 'prune'}>{busy === 'prune' ? 'Pruning…' : 'Prune now'}</Button>
          </Card>
        </>
      )}

      {selectedContainer && detailData && (
        <div className="drawer-overlay" onClick={closeDetail}>
          <div className="drawer" onClick={e => e.stopPropagation()}>
            <div className="drawer-header">
              <h2>{detailData.name} <span className="mono muted small">{detailData.id}</span></h2>
              <IconButton label="Close" icon={I.close} onClick={closeDetail} />
            </div>
            <div className="drawer-tabs">
              {(['overview', 'config', 'network', 'storage', 'resources', 'logs', 'exec'] as DetailTab[]).map(t => (
                <button key={t} className={`drawer-tab ${activeDetailTab === t ? 'active' : ''}`} onClick={() => setActiveDetailTab(t)}>{t.charAt(0).toUpperCase() + t.slice(1)}</button>
              ))}
            </div>
            <div className="drawer-content">
              {activeDetailTab === 'overview' && <OverviewTab data={detailData} onAction={handleAction} busy={busy === selectedContainer.id} onAutostart={setAutostart} onPolicy={setRestartPolicy} />}
              {activeDetailTab === 'config' && <ConfigTab data={detailData} />}
              {activeDetailTab === 'network' && <NetworkTab data={detailData} />}
              {activeDetailTab === 'storage' && <StorageTab data={detailData} />}
              {activeDetailTab === 'resources' && <ResourcesTab data={detailData} onUpdate={(id, u) => run('res', () => api.post(`/docker/containers/${id}/update`, u), 'Resource limits updated', () => { closeDetail(); refreshContainers() })} />}
              {activeDetailTab === 'logs' && <LogsTab tail={logTail} live={logLive} onTail={setLogTail} onLive={setLogLive} logs={logData} onLoad={loadLogs} />}
              {activeDetailTab === 'exec' && <ExecTab cmd={execCmd} onCmd={setExecCmd} output={execOutput} onRun={runExec} />}
            </div>
          </div>
        </div>
      )}
      {confirmModal}
    </div>
  )
}

// ---------------------------------------------------------------- pieces
function AppGroup({ app, open, busy, onToggle, onOpen, onAction, onAutostart, onGroupAction }: {
  app: App; open: boolean; busy: string | null; onToggle: () => void; onOpen: (c: DockerContainer) => void
  onAction: (a: string, c: Ref) => void; onAutostart: (c: Ref, on: boolean) => void; onGroupAction: (app: App, a: 'start' | 'stop' | 'restart') => void
}) {
  const total = app.items.length
  const tone = app.running === total ? 'good' : app.running === 0 ? 'bad' : 'warn'
  const groupBusy = busy === `app:${app.key}`
  const canStart = app.items.some(c => !['running', 'paused', 'restarting'].includes(c.status))
  const canStop = app.running + app.restarting > 0
  return (
    <section className={`app-group ${open ? 'open' : ''}`}>
      <header className="app-head" onClick={onToggle} role="button" tabIndex={0} aria-expanded={open}
        onKeyDown={e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); onToggle() } }}>
        <span className="chev">{I.chevron}</span>
        <span className={`dot ${tone}`} />
        <div className="app-title">
          <b>{app.name}</b>
          {app.dir && <span className="mono muted small ellipsis" title={app.dir}>{app.dir}</span>}
        </div>
        <Badge tone={tone}>{app.running}/{total} running</Badge>
        {app.restarting > 0 && <Badge tone="warn">{app.restarting} restarting</Badge>}
        <span className="spacer" />
        <div className="action-group" onClick={e => e.stopPropagation()}>
          <IconButton label={`Start all in ${app.name}`} icon={I.play} kind="primary" onClick={() => onGroupAction(app, 'start')} disabled={!canStart || groupBusy} />
          <IconButton label={`Restart all in ${app.name}`} icon={I.restart} onClick={() => onGroupAction(app, 'restart')} disabled={!canStop || groupBusy} />
          <IconButton label={`Stop all in ${app.name}`} icon={I.stop} onClick={() => onGroupAction(app, 'stop')} disabled={!canStop || groupBusy} />
        </div>
      </header>
      {open && (
        <div className="table-wrap">
          <table className="data-table compact">
            <thead><tr><th>Service</th><th>Status</th><th>Image</th><th>Ports</th><th title="Restart this container automatically when Docker starts (e.g. at boot)">Auto-start</th><th className="right">Actions</th></tr></thead>
            <tbody>
              {app.items.map(c => {
                const b = busy === c.id || groupBusy
                return (
                  <tr key={c.id} className="clickable" onClick={() => onOpen(c)}>
                    <td>
                      <div className="svc"><b>{c.service || c.name}</b>{c.oneoff && <Badge tone="info">one-off</Badge>}</div>
                      {c.service && c.service !== c.name && <div className="mono muted small">{c.name}</div>}
                    </td>
                    <td><Badge tone={STATUS_COLOR[c.status] ?? 'info'}>{c.status}</Badge></td>
                    <td className="mono ellipsis">{c.image}</td>
                    <td className="mono ellipsis">{c.ports.join(', ') || '—'}</td>
                    <td onClick={e => e.stopPropagation()}><Toggle checked={c.restart_policy !== 'no'} disabled={b} label={`Auto-start ${c.name}`} onChange={v => onAutostart(c, v)} /></td>
                    <td onClick={e => e.stopPropagation()}><ContainerActions c={c} busy={b} onAction={onAction} /></td>
                  </tr>
                )
              })}
            </tbody>
          </table>
        </div>
      )}
    </section>
  )
}

function ContainerActions({ c, busy, onAction }: { c: Ref & { status: string }; busy: boolean; onAction: (a: string, c: Ref) => void }) {
  return (
    <div className="action-group">
      {(c.status === 'running' || c.status === 'restarting') && <>
        {c.status === 'running' && <IconButton label="Pause" icon={I.pause} onClick={() => onAction('pause', c)} disabled={busy} />}
        <IconButton label="Restart" icon={I.restart} onClick={() => onAction('restart', c)} disabled={busy} />
        <IconButton label="Stop" icon={I.stop} onClick={() => onAction('stop', c)} disabled={busy} />
      </>}
      {c.status === 'paused' && <IconButton kind="primary" label="Resume" icon={I.play} onClick={() => onAction('unpause', c)} disabled={busy} />}
      {!['running', 'restarting', 'paused'].includes(c.status) && <IconButton kind="primary" label="Start" icon={I.play} onClick={() => onAction('start', c)} disabled={busy} />}
      <IconButton kind="danger" label="Remove" icon={I.trash} onClick={() => onAction('remove', c)} disabled={busy} />
    </div>
  )
}

function OverviewTab({ data, onAction, busy, onAutostart, onPolicy }: {
  data: DockerContainerDetails; onAction: (a: string, c: Ref) => void; busy: boolean
  onAutostart: (c: Ref, on: boolean) => void; onPolicy: (c: Ref, p: string) => void
}) {
  const ref = { id: data.id, name: data.name }
  return (
    <div className="detail-section">
      <div className="stats">
        <Stat label="Status" value={<Badge tone={STATUS_COLOR[data.status] ?? 'info'}>{data.status}</Badge>} />
        <Stat label="Exit code" value={data.exit_code} />
        <Stat label="Created" value={data.created} />
        <Stat label="Started" value={data.started_at} />
      </div>
      <h4>Now</h4>
      <div className="action-group left">
        {data.status === 'running' && <>
          <Button size="sm" icon={I.pause} onClick={() => onAction('pause', ref)} disabled={busy}>Pause</Button>
          <Button size="sm" icon={I.restart} onClick={() => onAction('restart', ref)} disabled={busy}>Restart</Button>
          <Button size="sm" icon={I.stop} onClick={() => onAction('stop', ref)} disabled={busy}>Stop</Button>
        </>}
        {data.status === 'paused' && <Button size="sm" kind="primary" icon={I.play} onClick={() => onAction('unpause', ref)} disabled={busy}>Resume</Button>}
        {data.status !== 'running' && data.status !== 'paused' && <Button size="sm" kind="primary" icon={I.play} onClick={() => onAction('start', ref)} disabled={busy}>Start</Button>}
        <Button size="sm" kind="danger" icon={I.trash} onClick={() => onAction('remove', ref)} disabled={busy}>Remove</Button>
      </div>
      <h4>On boot</h4>
      <div className="form-row">
        <Toggle checked={data.restart_policy !== 'no'} disabled={busy} label="Auto-start" onChange={v => onAutostart(ref, v)} />
        <span>Start automatically when Docker starts</span>
      </div>
      <div className="form-row">
        <span className="muted small">Restart policy</span>
        <Select value={data.restart_policy || 'no'} disabled={busy} onChange={e => onPolicy(ref, e.target.value)}>
          <option value="no">No restart</option>
          <option value="always">Always</option>
          <option value="unless-stopped">Unless stopped</option>
          <option value="on-failure">On failure</option>
        </Select>
        <span className="muted small">restarted {data.restart_count}×</span>
      </div>
    </div>
  )
}

const ConfigTab = ({ data }: { data: DockerContainerDetails }) => (
  <div className="detail-section">
    <h4>Environment variables</h4>
    <div className="code-box">{data.env.length ? data.env.map((e, i) => <div key={i}>{e}</div>) : <span className="muted">None</span>}</div>
    <h4>Labels</h4>
    <div className="code-box">{Object.keys(data.labels).length ? Object.entries(data.labels).map(([k, v]) => <div key={k}><b>{k}</b>: {v}</div>) : <span className="muted">None</span>}</div>
    <h4>Command</h4>
    <div className="code-box">{(data.entrypoint?.length ? data.entrypoint.join(' ') + ' ' : '') + (data.cmd ?? []).join(' ') || '—'}</div>
    <h4>Working directory</h4>
    <div className="code-box">{data.working_dir || '/'}</div>
    <h4>User</h4>
    <div className="code-box">{data.user || 'root'}</div>
  </div>
)

const NetworkTab = ({ data }: { data: DockerContainerDetails }) => (
  <div className="detail-section">
    <h4>Networks</h4>
    {Object.entries(data.networks).map(([name, net]) => (
      <div key={name} className="card">
        <div>{name}</div>
        <div className="stats"><Stat label="IP" value={net.ip || '—'} /><Stat label="Gateway" value={net.gateway || '—'} /><Stat label="MAC" value={net.mac || '—'} /></div>
      </div>
    ))}
    <h4>Ports</h4>
    <div className="code-box">{data.ports.length ? data.ports.map(p => <div key={p}>{p}</div>) : <span className="muted">No ports published</span>}</div>
  </div>
)

const StorageTab = ({ data }: { data: DockerContainerDetails }) => (
  <div className="detail-section">
    <h4>Mounts</h4>
    {data.mounts.length === 0 && <p className="muted">No mounts</p>}
    {data.mounts.map((m, i) => (
      <div key={i} className="card">
        <div className="mono">{m.source} → {m.destination}</div>
        <div className="stats"><Stat label="Type" value={m.type} /><Stat label="Access" value={m.rw ? 'Read/Write' : 'Read-only'} /></div>
      </div>
    ))}
  </div>
)

function ResourcesTab({ data, onUpdate }: { data: DockerContainerDetails; onUpdate: (id: string, u: Record<string, string>) => void }) {
  const r = data.resources
  const [u, setU] = useState({ cpus: '', memory: '', memory_swap: '', cpuset_cpus: r.cpuset_cpus, cpu_shares: String(r.cpu_shares), blkio_weight: String(r.blkio_weight) })
  const set = (k: keyof typeof u) => (e: React.ChangeEvent<HTMLInputElement>) => setU(x => ({ ...x, [k]: e.target.value }))
  // only send fields the user actually filled in
  const submit = () => onUpdate(data.id, Object.fromEntries(Object.entries(u).filter(([, v]) => v !== '')))
  const lim = (v: number) => (v ? fmt.mem(v / 1024 / 1024) : 'Unlimited')
  return (
    <div className="detail-section">
      <h4>Resource limits</h4>
      <div className="form-grid">
        <Input label="CPUs" type="number" value={u.cpus} onChange={set('cpus')} placeholder={r.cpus ? r.cpus.toFixed(1) : 'unlimited'} />
        <Input label="Memory limit" value={u.memory} onChange={set('memory')} placeholder={lim(r.memory_limit)} />
        <Input label="Memory + swap" value={u.memory_swap} onChange={set('memory_swap')} placeholder={lim(r.memory_swap_limit)} />
        <Input label="CPU set" value={u.cpuset_cpus} onChange={set('cpuset_cpus')} placeholder="e.g. 0,1" />
        <Input label="CPU shares" type="number" value={u.cpu_shares} onChange={set('cpu_shares')} />
        <Input label="Block I/O weight" type="number" value={u.blkio_weight} onChange={set('blkio_weight')} />
      </div>
      <Button kind="primary" onClick={submit}>Apply limits</Button>
      <h4>Current</h4>
      <div className="stats">
        <Stat label="CPUs" value={r.cpus ? `${r.cpus} cores` : 'Unlimited'} />
        <Stat label="Memory" value={lim(r.memory_limit)} />
        <Stat label="Swap" value={lim(r.memory_swap_limit)} />
        <Stat label="CPU set" value={r.cpuset_cpus || 'All'} />
        <Stat label="OOM adj" value={r.oom_score_adj} />
      </div>
    </div>
  )
}

const LogsTab = ({ tail, live, onTail, onLive, logs, onLoad }: {
  tail: number; live: boolean; onTail: (n: number) => void; onLive: (b: boolean) => void; logs: string; onLoad: () => void
}) => (
  <div className="detail-section">
    <div className="form-row">
      <Input type="number" value={String(tail)} onChange={e => onTail(parseInt(e.target.value) || 100)} style={{ width: 100 }} />
      <span className="muted small">lines</span>
      <Button kind="primary" size="sm" onClick={onLoad}>Load</Button>
      <label className="inline check"><input type="checkbox" checked={live} onChange={e => onLive(e.target.checked)} /> Auto-refresh</label>
    </div>
    <pre className="log-view">{logs || 'Click “Load” to fetch logs.'}</pre>
  </div>
)

const ExecTab = ({ cmd, onCmd, output, onRun }: { cmd: string; onCmd: (s: string) => void; output: string; onRun: () => void }) => (
  <div className="detail-section">
    <div className="form-row">
      <Input value={cmd} onChange={e => onCmd(e.target.value)} placeholder="Command, e.g. ls -la /app" style={{ flex: 1 }} />
      <Button kind="primary" onClick={onRun} disabled={!cmd.trim()}>Run</Button>
    </div>
    <pre className="log-view">{output || 'Output will appear here.'}</pre>
  </div>
)
