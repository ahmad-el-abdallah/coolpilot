import { useMemo, useState } from 'react'
import { api } from '../../shared/api/client'
import { usePoll, useToast } from '../../shared/hooks'
import { Button, Card, EscapeModal, Stat } from '../../shared/components'
import type { ProcessesState, ProcessInfo } from './types'

export function ProcessesPage() {
  const { data, refresh, error } = usePoll<ProcessesState>('/processes', 5000)
  const toast = useToast()
  const [cleanBusy, setCleanBusy] = useState(false)
  const [cleanModal, setCleanModal] = useState(false)
  const [compact, setCompact] = useState(false)
  const [sortKey, setSortKey] = useState<keyof ProcessInfo>('rss_kb')
  const [sortDesc, setSortDesc] = useState(true)
  const [filter, setFilter] = useState('')

  const sorted = useMemo(() => {
    let procs = data?.processes ?? []
    if (filter) {
      const f = filter.toLowerCase()
      procs = procs.filter(p =>
        p.name.toLowerCase().includes(f) ||
        p.cmdline.toLowerCase().includes(f) ||
        String(p.pid).includes(f)
      )
    }
    procs = [...procs].sort((a, b) => {
      const av = a[sortKey], bv = b[sortKey]
      if (av === bv) return 0
      const cmp = av > bv ? 1 : -1
      return sortDesc ? -cmp : cmp
    })
    return procs
  }, [data?.processes, filter, sortKey, sortDesc])

  const handleClean = async () => {
    setCleanBusy(true)
    setCleanModal(false)
    try {
      const r = await api.post<{ freed_gb: number }>('/processes/clean', { compact })
      toast('ok', `Freed ${r.freed_gb.toFixed(2)} GB of cached memory`)
      refresh()
    } catch (e) {
      toast('error', (e as Error).message)
    } finally {
      setCleanBusy(false)
    }
  }

  const th = (key: keyof ProcessInfo, label: string) => (
    <th onClick={() => {
      setSortKey(key)
      setSortDesc(prev => prev && sortKey === key ? !sortDesc : true)
    }} style={{ cursor: 'pointer', userSelect: 'none' }}>
      {label} {sortKey === key ? (sortDesc ? ' ▼' : ' ▲') : ''}
    </th>
  )

  return (
    <div className="page">
      {error && <div className="banner bad">Backend unreachable: {error}</div>}

      <Card title="Memory Processes" subtitle="Top processes by RAM usage (RSS)">
        <div className="row wrap" style={{ gap: '12px', marginBottom: '12px', alignItems: 'center' }}>
          <input
            type="text"
            placeholder="Filter by name, PID, or command…"
            value={filter}
            onChange={e => setFilter(e.target.value)}
            style={{ flex: 1, maxWidth: '400px' }}
          />
          <Button kind="primary" onClick={() => setCleanModal(true)} disabled={cleanBusy}>
            {cleanBusy ? 'Cleaning…' : 'Clean RAM (drop caches)'}
          </Button>
        </div>

        <div style={{ overflowX: 'auto' }}>
          <table className="data-table">
            <thead>
              <tr>
                {th('pid', 'PID')}
                {th('name', 'Name')}
                {th('rss_gb', 'RSS (GB)')}
                {th('pct_mem', '%MEM')}
                <th>Command</th>
              </tr>
            </thead>
            <tbody>
              {sorted.map(p => (
                <tr key={p.pid}>
                  <td className="mono">{p.pid}</td>
                  <td><b>{p.name}</b></td>
                  <td className="mono">{p.rss_gb.toFixed(2)}</td>
                  <td className="mono">{p.pct_mem.toFixed(1)}%</td>
                  <td className="mono" style={{ maxWidth: '500px', whiteSpace: 'nowrap', overflow: 'hidden', textOverflow: 'ellipsis' }}>
                    {p.cmdline}
                  </td>
                </tr>
              ))}
              {sorted.length === 0 && (
                <tr><td colSpan={5} className="muted" style={{ textAlign: 'center' }}>No processes found</td></tr>
              )}
            </tbody>
          </table>
        </div>

        {data?.swap && data.swap.total_kb > 0 && (
          <Card title="Swap" className="mt-4">
            <div className="stats">
              <Stat label="Used" value={`${data.swap.used_gb} / ${data.swap.total_gb} GB`} />
              <Stat label="Usage" value={`${data.swap.pct_used}%`} />
              <Stat label="Free" value={`${data.swap.free_gb} GB`} />
            </div>
          </Card>
        )}
      </Card>

      {cleanModal && (
        <EscapeModal
          title="Clean RAM?"
          onClose={() => !cleanBusy && setCleanModal(false)}
          actions={<>
            <span className="spacer" />
            <Button kind="ghost" onClick={() => setCleanModal(false)} disabled={cleanBusy}>Cancel</Button>
            <Button kind="primary" onClick={handleClean} disabled={cleanBusy}>
              {cleanBusy ? 'Cleaning…' : 'Clean Now'}
            </Button>
          </>}
        >
          <p>This writes <code>3</code> to <code>/proc/sys/vm/drop_caches</code>, which frees:</p>
          <ul className="plain-list">
            <li><b>Pagecache</b> — cached file data</li>
            <li><b>Dentries</b> — directory entry cache</li>
            <li><b>Inodes</b> — inode cache</li>
          </ul>
          <p><b>Safe:</b> Does not kill processes or swap out anonymous memory. May cause brief I/O spike as cached files are re-read.</p>
          <label className="inline check" style={{ marginTop: '12px' }}>
            <input type="checkbox" checked={compact} onChange={e => setCompact(e.target.checked)} disabled={cleanBusy} />
            Also compact memory (<code>compact_memory</code>) — may stall system briefly, useful for fragmentation
          </label>
        </EscapeModal>
      )}
    </div>
  )
}
