import { useState } from 'react'
import { fmt } from '../../shared/format'
import { Badge, Button, Input, Select, Stat, Toggle } from '../../shared/components'
import { STATUS_COLOR } from './containerStatus'
import { ICONS } from './icons'
import type { ContainerRef, DockerContainerDetails } from './types'

export function DrawerOverview({ data, onAction, busy, onAutostart, onPolicy }: {
  data: DockerContainerDetails; onAction: (a: string, c: ContainerRef) => void; busy: boolean
  onAutostart: (c: ContainerRef, on: boolean) => void; onPolicy: (c: ContainerRef, p: string) => void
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
          <Button size="sm" icon={ICONS.pause} onClick={() => onAction('pause', ref)} disabled={busy}>Pause</Button>
          <Button size="sm" icon={ICONS.restart} onClick={() => onAction('restart', ref)} disabled={busy}>Restart</Button>
          <Button size="sm" icon={ICONS.stop} onClick={() => onAction('stop', ref)} disabled={busy}>Stop</Button>
        </>}
        {data.status === 'paused' && <Button size="sm" kind="primary" icon={ICONS.play} onClick={() => onAction('unpause', ref)} disabled={busy}>Resume</Button>}
        {data.status !== 'running' && data.status !== 'paused' && <Button size="sm" kind="primary" icon={ICONS.play} onClick={() => onAction('start', ref)} disabled={busy}>Start</Button>}
        <Button size="sm" kind="danger" icon={ICONS.trash} onClick={() => onAction('remove', ref)} disabled={busy}>Remove</Button>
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

export const DrawerConfig = ({ data }: { data: DockerContainerDetails }) => (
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

export const DrawerNetwork = ({ data }: { data: DockerContainerDetails }) => (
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

export const DrawerStorage = ({ data }: { data: DockerContainerDetails }) => (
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

export function DrawerLimits({ data, onUpdate }: { data: DockerContainerDetails; onUpdate: (id: string, u: Record<string, string>) => void }) {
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

export const DrawerLogs = ({ tail, live, onTail, onLive, logs, onLoad }: {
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

export const DrawerExec = ({ cmd, onCmd, output, onRun }: { cmd: string; onCmd: (s: string) => void; output: string; onRun: () => void }) => (
  <div className="detail-section">
    <div className="form-row">
      <Input value={cmd} onChange={e => onCmd(e.target.value)} placeholder="Command, e.g. ls -la /app" style={{ flex: 1 }} />
      <Button kind="primary" onClick={onRun} disabled={!cmd.trim()}>Run</Button>
    </div>
    <pre className="log-view">{output || 'Output will appear here.'}</pre>
  </div>
)
