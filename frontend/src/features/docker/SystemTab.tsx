import { Button, Card, Stat } from '../../shared/components'
import { formatBytes } from './formatBytes'
import { ICONS } from './icons'
import type { DockerSystemDf } from './types'

export type PruneOptions = { containers: boolean; images: boolean; volumes: boolean; networks: boolean; builder: boolean }

/** Disk space Docker uses, and clearing what is unused. */
export function SystemTab({ systemDf, busy, pruneOptions, setPruneOptions, onPrune }: {
  systemDf: DockerSystemDf | null; busy: string | null; pruneOptions: PruneOptions
  setPruneOptions: React.Dispatch<React.SetStateAction<PruneOptions>>; onPrune: () => void
}) {
  return (
    <>
      <div className="grid4">
        <Card title="Images"><Stat label="Disk used" value={formatBytes(systemDf?.images_size)} sub={systemDf?.images != null ? `${systemDf.images} image(s)` : undefined} /></Card>
        <Card title="Containers"><Stat label="Writable layers" value={formatBytes(systemDf?.containers_size)} sub={systemDf?.containers != null ? `${systemDf.containers} container(s)` : undefined} /></Card>
        <Card title="Volumes"><Stat label="Disk used" value={formatBytes(systemDf?.volumes_size)} sub={systemDf?.volumes != null ? `${systemDf.volumes} volume(s)` : undefined} /></Card>
        <Card title="Build cache"><Stat label="Disk used" value={formatBytes(systemDf?.build_cache_size)} sub={systemDf?.build_cache != null ? `${systemDf.build_cache} entr${systemDf.build_cache === 1 ? 'y' : 'ies'}` : undefined} /></Card>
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
        <Button kind="danger" icon={ICONS.trash} onClick={onPrune} disabled={busy === 'prune'}>{busy === 'prune' ? 'Pruning…' : 'Prune now'}</Button>
      </Card>
    </>
  )
}
