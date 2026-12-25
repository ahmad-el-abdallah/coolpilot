import { lazy, type ComponentType, type ReactNode } from 'react'
import { DashboardPage } from '../features/dashboard/DashboardPage'
import { BellIcon, BoltIcon, ChipIcon, DisplaysIcon, DockerIcon, NightLightIcon, OmoAgentIcon, VibeIcon, WipeIcon, WorkspacesIcon } from './icons'

/** Open a page, and scroll to one of its elements. */
export type Go = (page: string, anchor?: string) => void
type PageInfo = { id: string; label: string; icon: ReactNode; keywords: string; Page: ComponentType<{ go: Go }> }

export const PAGES = [
  {
    id: 'dashboard', label: 'Dashboard', icon: '◉',
    keywords: 'home overview sensors temperature live stability',
    Page: DashboardPage,
  },
  {
    id: 'stability', label: 'Stability mode', icon: '⛨',
    keywords: 'stability safe workaround freeze crash protect configure preset cool',
    Page: lazy(() => import('../features/power/StabilityPage').then((m) => ({ default: m.StabilityPage }))),
  },
  {
    id: 'power', label: 'Power & CPU', icon: <BoltIcon />,
    keywords: 'silent quiet mode ghz frequency boost watts tdp',
    Page: lazy(() => import('../features/power/PowerPage').then((m) => ({ default: m.PowerPage }))),
  },
  {
    id: 'fans', label: 'Fans', icon: '✱',
    keywords: 'fan curve rpm noise cooling',
    Page: lazy(() => import('../features/power/FansPage').then((m) => ({ default: m.FansPage }))),
  },
  {
    id: 'gpu', label: 'GPU', icon: '▣',
    keywords: 'nvidia rtx graphics',
    Page: lazy(() => import('../features/power/GpuPage').then((m) => ({ default: m.GpuPage }))),
  },
  {
    id: 'battery', label: 'Battery & Display', icon: '▭',
    keywords: 'charge limit brightness keyboard backlight screen',
    Page: lazy(() => import('../features/devices/BatteryPage').then((m) => ({ default: m.BatteryPage }))),
  },
  {
    id: 'input', label: 'Input & Keyboard', icon: '⌨',
    keywords: 'touchpad mouse pointer speed sensitivity keyboard rgb color backlight lighting aura effect',
    Page: lazy(() => import('../features/devices/InputPage').then((m) => ({ default: m.InputPage }))),
  },
  {
    id: 'displays', label: 'Displays', icon: <DisplaysIcon />,
    keywords: 'monitor screen resolution scale refresh rate arrangement position primary main mirror duplicate extend project external hdmi',
    Page: lazy(() => import('../features/devices/DisplaysPage').then((m) => ({ default: m.DisplaysPage }))),
  },
  {
    id: 'workspaces', label: 'Workspaces', icon: <WorkspacesIcon />,
    keywords: 'workspace switch move window desktop hyprland',
    Page: lazy(() => import('../features/devices/WorkspacesPage').then((m) => ({ default: m.WorkspacesPage }))),
  },
  {
    id: 'nightlight', label: 'Night Light', icon: <NightLightIcon />,
    keywords: 'blue light filter hyprsunset warm screen color temperature schedule night',
    Page: lazy(() => import('../features/devices/NightLightPage').then((m) => ({ default: m.NightLightPage }))),
  },
  {
    id: 'processes', label: 'Processes', icon: <ChipIcon />,
    keywords: 'memory ram process top htop clean drop caches',
    Page: lazy(() => import('../features/processes/ProcessesPage').then((m) => ({ default: m.ProcessesPage }))),
  },
  {
    id: 'docker', label: 'Docker', icon: <DockerIcon />,
    keywords: 'container docker compose start stop restart logs resources cpu memory',
    Page: lazy(() => import('../features/docker/DockerPage').then((m) => ({ default: m.DockerPage }))),
  },
  {
    id: 'vibe', label: 'Set up Vibe', icon: <VibeIcon />,
    keywords: 'vibe code projects development github git repositories repos clone folder icon install setup gh',
    Page: lazy(() => import('../features/vibe/VibePage').then((m) => ({ default: m.VibePage }))),
  },
  {
    id: 'omega-agent', label: 'Omo Agent', icon: <OmoAgentIcon />,
    keywords: 'omega agent llm ai model qwen cuda setup install local chat gguf',
    Page: lazy(() => import('../features/omo-agent/OmoAgentPage').then((m) => ({ default: m.OmoAgentPage }))),
  },
  {
    id: 'wipe', label: 'Wipe files', icon: <WipeIcon />,
    keywords: 'wipe shred secure delete erase overwrite files folders free space privacy recover recovery ssd drive',
    Page: lazy(() => import('../features/wipe-files/WipeFilesPage').then((m) => ({ default: m.WipeFilesPage }))),
  },
  {
    id: 'profiles', label: 'Profiles & backup', icon: '☰',
    keywords: 'save preset boot startup backup restore export import file reinstall',
    Page: lazy(() => import('../features/profiles/ProfilesPage').then((m) => ({ default: m.ProfilesPage }))),
  },
  {
    id: 'alerts', label: 'Alerts', icon: <BellIcon />,
    keywords: 'alerts notifications notify desktop popup warning hot temperature crash',
    Page: lazy(() => import('../features/alerts/AlertsPage').then((m) => ({ default: m.AlertsPage }))),
  },
  {
    id: 'history', label: 'History & black box', icon: '◷',
    keywords: 'history chart graph black box recorder crash timeline temperature over time',
    Page: lazy(() => import('../features/diagnostics/HistoryPage').then((m) => ({ default: m.HistoryPage }))),
  },
  {
    id: 'report', label: 'Repair report', icon: '▤',
    keywords: 'repair report warranty service center pdf print export evidence',
    Page: lazy(() => import('../features/diagnostics/RepairReportPage').then((m) => ({ default: m.RepairReportPage }))),
  },
  {
    id: 'diagnostics', label: 'Crash diagnostics', icon: '⚠',
    keywords: 'crash freeze test stress log report history',
    Page: lazy(() => import('../features/diagnostics/CrashDiagnosticsPage').then((m) => ({ default: m.CrashDiagnosticsPage }))),
  },
  {
    id: 'system', label: 'System & warranty', icon: 'ⓘ',
    keywords: 'serial bios warranty info model',
    Page: lazy(() => import('../features/system/SystemPage').then((m) => ({ default: m.SystemPage }))),
  },
] as const satisfies PageInfo[]

export type PageId = (typeof PAGES)[number]['id']

export const NAV_SECTIONS: { label: string; pageIds: PageId[] }[] = [
  { label: 'Overview', pageIds: ['dashboard'] },
  { label: 'Power & Performance', pageIds: ['stability', 'power', 'fans', 'gpu'] },
  { label: 'Devices & Display', pageIds: ['battery', 'displays', 'input', 'workspaces', 'nightlight'] },
  { label: 'Containers', pageIds: ['docker'] },
  { label: 'Development', pageIds: ['vibe'] },
  { label: 'Local AI', pageIds: ['omega-agent'] },
  { label: 'System Resources', pageIds: ['processes'] },
  { label: 'Privacy & Storage', pageIds: ['wipe'] },
  { label: 'Profiles & Automation', pageIds: ['profiles', 'alerts'] },
  { label: 'Diagnostics', pageIds: ['history', 'report', 'diagnostics'] },
  { label: 'System', pageIds: ['system'] },
]

export const PAGE_BY_ID = Object.fromEntries(PAGES.map((p) => [p.id, p])) as Record<PageId, (typeof PAGES)[number]>

/** The page in the address bar. The ids are part of the URL (#/fans), so they never change. */
export const pageFromHash = (): PageId => {
  const h = location.hash.replace('#/', '').split('?')[0]
  return (PAGES.some((p) => p.id === h) ? h : 'dashboard') as PageId
}
