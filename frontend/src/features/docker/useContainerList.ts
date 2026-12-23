import { useMemo, useState } from 'react'
import { groupByApp } from './containerApps'
import type { DockerContainer } from './types'

function loadPreference<T>(key: string, fallback: T): T {
  try { const v = localStorage.getItem(key); return v ? JSON.parse(v) as T : fallback } catch { return fallback }
}
function savePreference(key: string, value: unknown) {
  try { localStorage.setItem(key, JSON.stringify(value)) } catch { /* storage unavailable */ }
}

/** Filter, sorting and grouping of the containers; the view and the closed groups are remembered in the browser. */
export function useContainerList(containersData: DockerContainer[] | null) {
  const [filter, setFilter] = useState('')
  const [sortKey, setSortKey] = useState<keyof DockerContainer>('name')
  const [sortDesc, setSortDesc] = useState(false)
  const [view, setViewState] = useState<'apps' | 'all'>(() => loadPreference('docker.view', 'apps'))
  const [collapsed, setCollapsed] = useState<Record<string, boolean>>(() => loadPreference('docker.collapsed', {}))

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

  const setView = (v: 'apps' | 'all') => { setViewState(v); savePreference('docker.view', v) }
  const toggleGroup = (key: string) => setCollapsed(c => { const n = { ...c, [key]: !c[key] }; savePreference('docker.collapsed', n); return n })
  const sortBy = (key: keyof DockerContainer) => {
    if (sortKey === key) setSortDesc(d => !d)
    else { setSortKey(key); setSortDesc(false) }
  }
  return { filter, setFilter, sortKey, sortDesc, sortBy, view, setView, collapsed, toggleGroup, sorted, apps, allApps }
}
export type ContainerList = ReturnType<typeof useContainerList>
