import type { DockerContainer } from './types'

/** The containers of one Docker Compose project. */
export type ContainerApp = { key: string; name: string; dir: string; items: DockerContainer[]; running: number; restarting: number }
const STANDALONE = '__standalone__'

/** One group per Docker Compose project ("app"); containers without one go to "Standalone". */
export function groupByApp(list: DockerContainer[]): ContainerApp[] {
  const map = new Map<string, ContainerApp>()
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
