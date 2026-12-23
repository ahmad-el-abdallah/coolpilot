import { fmt } from '../../shared/format'
import { Card, Sparkline } from '../../shared/components'
import type { ContainerApp } from './containerApps'
import type { DockerContainer, DockerStats } from './types'

/** Live CPU, memory, network and disk use, per app and per container. */
export function ResourcesTab({ containersData, allApps, statsMap, history }: {
  containersData: DockerContainer[] | null; allApps: ContainerApp[]
  statsMap: Record<string, DockerStats>; history: Record<string, DockerStats[]>
}) {
  return (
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
  )
}
