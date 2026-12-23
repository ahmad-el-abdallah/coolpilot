import { IconButton } from '../../shared/components'
import {
  DrawerConfig, DrawerExec, DrawerLimits, DrawerLogs, DrawerNetwork, DrawerOverview, DrawerStorage,
} from './drawerTabs'
import { ICONS } from './icons'
import type { ContainerRef } from './types'
import { DRAWER_TABS, type ContainerDrawerState } from './useContainerDrawer'

/** The side drawer with everything about one container. */
export function ContainerDrawer({ drawer, busy, handleAction, setAutostart, setRestartPolicy, updateLimits }: {
  drawer: ContainerDrawerState; busy: string | null; handleAction: (action: string, c: ContainerRef) => void
  setAutostart: (c: ContainerRef, on: boolean) => void; setRestartPolicy: (c: ContainerRef, policy: string) => void
  updateLimits: (id: string, limits: Record<string, string>) => void
}) {
  const { container, details, tab, setTab, close } = drawer
  if (!container || !details) return null
  return (
    <div className="drawer-overlay" onClick={close}>
      <div className="drawer" onClick={e => e.stopPropagation()}>
        <div className="drawer-header">
          <h2>{details.name} <span className="mono muted small">{details.id}</span></h2>
          <IconButton label="Close" icon={ICONS.close} onClick={close} />
        </div>
        <div className="drawer-tabs">
          {DRAWER_TABS.map(t => (
            <button key={t} className={`drawer-tab ${tab === t ? 'active' : ''}`} onClick={() => setTab(t)}>{t.charAt(0).toUpperCase() + t.slice(1)}</button>
          ))}
        </div>
        <div className="drawer-content">
          {tab === 'overview' && <DrawerOverview data={details} onAction={handleAction} busy={busy === container.id} onAutostart={setAutostart} onPolicy={setRestartPolicy} />}
          {tab === 'config' && <DrawerConfig data={details} />}
          {tab === 'network' && <DrawerNetwork data={details} />}
          {tab === 'storage' && <DrawerStorage data={details} />}
          {tab === 'resources' && <DrawerLimits data={details} onUpdate={updateLimits} />}
          {tab === 'logs' && <DrawerLogs tail={drawer.logTail} live={drawer.logLive} onTail={drawer.setLogTail} onLive={drawer.setLogLive} logs={drawer.logs} onLoad={drawer.loadLogs} />}
          {tab === 'exec' && <DrawerExec cmd={drawer.execCmd} onCmd={drawer.setExecCmd} output={drawer.execOutput} onRun={drawer.runExec} />}
        </div>
      </div>
    </div>
  )
}
