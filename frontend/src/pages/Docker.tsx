import { useEffect, useMemo, useState } from 'react'
import { api, type DockerContainer, type DockerStats } from '../api'
import { Badge, Button, Card, Sparkline, Stat } from '../components/ui'
import { Modal } from '../components/Modal'
import { usePoll, useToast } from '../hooks'

const STATUS_COLOR: Record<string, 'good' | 'warn' | 'bad' | 'info'> = {
  running: 'good',
  restarting: 'warn',
  paused: 'info',
  exited: 'bad',
  dead: 'bad',
  created: 'info',
}

export function Docker() {
  const { data: containersData, refresh: refreshContainers, error: containersError } = usePoll<DockerContainer[]>('/docker/containers', 5000)
  const { data: statsData, error: statsError } = usePoll<DockerStats[]>('/docker/stats', 2000)
  const { data: availableData } = usePoll<{ available: boolean }>('/docker/available', 30000)
  const toast = useToast()
  const [busy, setBusy] = useState<string | null>(null)
  const [filter, setFilter] = useState('')
  const [sortKey, setSortKey] = useState<keyof DockerContainer>('name')
  const [sortDesc, setSortDesc] = useState(false)
  const [modal, setModal] = useState<{ type: 'confirm'; action: string; container: DockerContainer | null } | null>(null)
  const [history, setHistory] = useState<Record<string, DockerStats[]>>({})

  // Build stats history for sparklines
  useEffect(() => {
    if (!statsData) return
    setHistory(prev => {
      const next = { ...prev }
      for (const s of statsData) {
        const arr = next[s.id] ?? []
        next[s.id] = [...arr.slice(-59), s]
      }
      return next
    })
  }, [statsData])

  const statsMap = useMemo(() => {
    const map: Record<string, DockerStats> = {}
    if (statsData) {
      for (const s of statsData) map[s.id] = s
    }
    return map
  }, [statsData])

  const sorted = useMemo(() => {
    let items = containersData ?? []
    if (filter) {
      const f = filter.toLowerCase()
      items = items.filter(c =>
        c.name.toLowerCase().includes(f) ||
        c.image.toLowerCase().includes(f) ||
        c.status.toLowerCase().includes(f)
      )
    }
    items = [...items].sort((a, b) => {
      const av = a[sortKey], bv = b[sortKey]
      if (av === bv) return 0
      const cmp = av > bv ? 1 : -1
      return sortDesc ? -cmp : cmp
    })
    return items
  }, [containersData, filter, sortKey, sortDesc])

  const th = (key: keyof DockerContainer, label: string) => (
    <th onClick={() => {
      setSortKey(key)
      setSortDesc(prev => prev && sortKey === key ? !sortDesc : true)
    }} style={{ cursor: 'pointer', userSelect: 'none' }}>
      {label} {sortKey === key ? (sortDesc ? ' ▼' : ' ▲') : ''}
    </th>
  )

  const handleAction = async (action: string, container: DockerContainer, timeout?: number) => {
    setBusy(container.id)
    try {
      if (action === 'start') await api.post(`/docker/containers/${container.id}/start`)
      else if (action === 'stop') await api.post(`/docker/containers/${container.id}/stop`, { timeout: String(timeout ?? 10) })
      else if (action === 'restart') await api.post(`/docker/containers/${container.id}/restart`)
      toast('ok', `Container ${container.name} ${action}ed`)
      refreshContainers()
    } catch (e) {
      toast('error', (e as Error).message)
    } finally {
      setBusy(null)
    }
  }

  const handleRestartPolicy = async (container: DockerContainer) => {
    const policy = prompt(`Set restart policy for ${container.name}:`, container.restart_policy || 'unless-stopped')
    if (!policy) return
    setBusy(container.id)
    try {
      await api.post(`/docker/containers/${container.id}/restart-policy`, { policy })
      toast('ok', `Restart policy set to ${policy}`)
      refreshContainers()
    } catch (e) {
      toast('error', (e as Error).message)
    } finally {
      setBusy(null)
    }
  }

  const confirmAction = (action: string, container: DockerContainer) => {
    if (action === 'stop' || action === 'restart') {
      setModal({ type: 'confirm', action, container })
    } else {
      handleAction(action, container)
    }
  }

  const executeConfirmed = () => {
    if (modal) handleAction(modal.action, modal.container!)
    setModal(null)
  }

  if (!availableData?.available) {
    return (
      <div className="page">
        <Card title="Docker" subtitle="Docker is not available on this system">
          <p className="muted">Docker daemon not running or Docker not installed.</p>
          <p className="muted">Install Docker and start the daemon to manage containers here.</p>
        </Card>
      </div>
    )
  }

  return (
    <div className="page">
      {(containersError || statsError) && <div className="banner bad">Backend error: {containersError || statsError}</div>}

      <Card title="Containers" subtitle={`${containersData?.length ?? 0} container(s)`}>
        <div className="row wrap" style={{ gap: '12px', marginBottom: '12px', alignItems: 'center' }}>
          <input
            type="text"
            placeholder="Filter by name, image, status…"
            value={filter}
            onChange={e => setFilter(e.target.value)}
            style={{ flex: 1, maxWidth: '400px' }}
          />
          <Button kind="ghost" onClick={refreshContainers} disabled={!!busy}>
            {busy ? 'Refreshing…' : 'Refresh'}
          </Button>
        </div>

        <div style={{ overflowX: 'auto' }}>
          <table className="data-table">
            <thead>
              <tr>
                {th('name', 'Name')}
                {th('image', 'Image')}
                <th onClick={() => { setSortKey('status'); setSortDesc(prev => prev && sortKey === 'status' ? !sortDesc : true) }} style={{ cursor: 'pointer', userSelect: 'none' }}>
                  Status {sortKey === 'status' ? (sortDesc ? ' ▼' : ' ▲') : ''}
                </th>
                {th('ports', 'Ports')}
                <th onClick={() => { setSortKey('restart_policy'); setSortDesc(prev => prev && sortKey === 'restart_policy' ? !sortDesc : true) }} style={{ cursor: 'pointer', userSelect: 'none' }}>
                  Restart Policy {sortKey === 'restart_policy' ? (sortDesc ? ' ▼' : ' ▲') : ''}
                </th>
                {th('created', 'Created')}
                <th>Actions</th>
              </tr>
            </thead>
            <tbody>
              {sorted.map(c => {
                const statusTone = STATUS_COLOR[c.status] ?? 'info'
                return (
                  <tr key={c.id}>
                    <td><b>{c.name}</b></td>
                    <td className="mono">{c.image}</td>
                    <td><Badge tone={statusTone}>{c.status}</Badge></td>
                    <td className="mono" style={{ maxWidth: '200px', whiteSpace: 'nowrap', overflow: 'hidden', textOverflow: 'ellipsis' }}>
                      {c.ports.join(', ') || '—'}
                    </td>
                    <td className="mono">{c.restart_policy || 'no'}</td>
                    <td className="mono">{c.created}</td>
                    <td style={{ whiteSpace: 'nowrap', gap: '8px', display: 'flex', alignItems: 'center' }}>
                      {c.status === 'running' && (
                        <>
                          <Button kind="ghost" size="sm" onClick={() => confirmAction('stop', c)} disabled={busy === c.id}>
                            Stop
                          </Button>
                          <Button kind="ghost" size="sm" onClick={() => confirmAction('restart', c)} disabled={busy === c.id}>
                            Restart
                          </Button>
                        </>
                      )}
                      {c.status !== 'running' && (
                        <Button kind="primary" size="sm" onClick={() => handleAction('start', c)} disabled={busy === c.id}>
                          Start
                        </Button>
                      )}
                      <Button kind="ghost" size="sm" onClick={() => handleRestartPolicy(c)} disabled={busy === c.id} title="Change restart policy">
                        ⟳
                      </Button>
                    </td>
                  </tr>
                )
              })}
              {sorted.length === 0 && (
                <tr><td colSpan={7} className="muted" style={{ textAlign: 'center' }}>No containers found</td></tr>
              )}
            </tbody>
          </table>
        </div>
      </Card>

      {containersData && containersData.length > 0 && (
        <Card title="Resource Usage" subtitle="Real-time stats (polled every 2s)">
          <div style={{ overflowX: 'auto' }}>
            <table className="data-table">
              <thead>
                <tr>
                  <th>Container</th>
                  <th>CPU %</th>
                  <th>Memory</th>
                  <th>Mem %</th>
                  <th>Net I/O (MB)</th>
                  <th>Block I/O (MB)</th>
                  <th>PIDs</th>
                </tr>
              </thead>
              <tbody>
                {containersData.map(c => {
                  const stats = statsMap[c.id]
                  if (!stats) {
                    return (
                      <tr key={c.id}>
                        <td><b>{c.name}</b></td>
                        <td colSpan={6} className="muted">No stats (container not running?)</td>
                      </tr>
                    )
                  }
                  return (
                    <tr key={c.id}>
                      <td><b>{c.name}</b></td>
                      <td className="mono">{stats.cpu_percent.toFixed(1)}%</td>
                      <td className="mono">{stats.memory_usage_mb.toFixed(1)} / {stats.memory_limit_mb.toFixed(1)} MB</td>
                      <td className="mono">{stats.memory_percent.toFixed(1)}%</td>
                      <td className="mono">{stats.network_rx_mb.toFixed(1)} ↓ / {stats.network_tx_mb.toFixed(1)} ↑</td>
                      <td className="mono">{stats.block_read_mb.toFixed(1)} ↓ / {stats.block_write_mb.toFixed(1)} ↑</td>
                      <td className="mono">{stats.pids}</td>
                    </tr>
                  )
                })}
              </tbody>
            </table>
          </div>

          <div className="grid4" style={{ marginTop: '16px' }}>
            {containersData.filter(c => statsMap[c.id]).map(c => {
              const stats = statsMap[c.id]!
              const h = history[c.id] ?? []
              const cpuHist = h.map(s => s.cpu_percent)
              const memHist = h.map(s => s.memory_percent)
              return (
                <Card key={c.id} title={c.name} subtitle={`${stats.cpu_percent.toFixed(1)}% CPU · ${stats.memory_percent.toFixed(1)}% Mem`}>
                  <div className="stats">
                    <Stat label="CPU" value={`${stats.cpu_percent.toFixed(1)}%`} />
                    <Stat label="Memory" value={`${stats.memory_usage_mb.toFixed(1)} / ${stats.memory_limit_mb.toFixed(1)} MB`} />
                    <Stat label="Net" value={`${stats.network_rx_mb.toFixed(1)}↓ / ${stats.network_tx_mb.toFixed(1)}↑ MB`} />
                    <Stat label="Disk" value={`${stats.block_read_mb.toFixed(1)}↓ / ${stats.block_write_mb.toFixed(1)}↑ MB`} />
                  </div>
                  <div className="row" style={{ gap: '16px' }}>
                    <div style={{ flex: 1 }}><Sparkline values={cpuHist} max={100} color="var(--orange)" /></div>
                    <div style={{ flex: 1 }}><Sparkline values={memHist} max={100} color="var(--blue)" /></div>
                  </div>
                </Card>
              )
            })}
          </div>
        </Card>
      )}

      {modal && (
        <Modal
          title={`Confirm ${modal.action}`}
          onClose={() => setModal(null)}
          actions={<>
            <span className="spacer" />
            <Button kind="ghost" onClick={() => setModal(null)}>Cancel</Button>
            <Button kind={modal.action === 'stop' ? 'danger' : 'primary'} onClick={executeConfirmed}>{modal.action}</Button>
          </>}
        >
          <p>Are you sure you want to <b>{modal.action}</b> container <b>{modal.container?.name}</b>?</p>
        </Modal>
      )}
    </div>
  )
}