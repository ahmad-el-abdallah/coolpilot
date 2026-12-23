import { Fragment, Suspense, lazy, useCallback, useEffect, useMemo, useState } from 'react'
import { api, type Setting } from './api'
import { SearchPalette, type SearchItem } from './components/SearchPalette'
import { SettingsContext, ToastContext, usePoll, type Toast } from './hooks'
const Alerts = lazy(() => import('./pages/Alerts').then((m) => ({ default: m.Alerts })))
const Battery = lazy(() => import('./pages/Battery').then((m) => ({ default: m.Battery })))
const OmegaAgent = lazy(() => import('./pages/OmegaAgent').then((m) => ({ default: m.OmegaAgent })))
import { Dashboard } from './pages/Dashboard'
const Diagnostics = lazy(() => import('./pages/Diagnostics').then((m) => ({ default: m.Diagnostics })))
const Docker = lazy(() => import('./pages/Docker').then((m) => ({ default: m.Docker })))
const Fans = lazy(() => import('./pages/Fans').then((m) => ({ default: m.Fans })))
const Gpu = lazy(() => import('./pages/Gpu').then((m) => ({ default: m.Gpu })))
const Displays = lazy(() => import('./pages/Displays').then((m) => ({ default: m.Displays })))
const History = lazy(() => import('./pages/History').then((m) => ({ default: m.History })))
const Input = lazy(() => import('./pages/Input').then((m) => ({ default: m.Input })))
const NightLight = lazy(() => import('./pages/NightLight').then((m) => ({ default: m.NightLight })))
const Power = lazy(() => import('./pages/Power').then((m) => ({ default: m.Power })))
const Processes = lazy(() => import('./pages/Processes').then((m) => ({ default: m.Processes })))
const Profiles = lazy(() => import('./pages/Profiles').then((m) => ({ default: m.Profiles })))
const Report = lazy(() => import('./pages/Report').then((m) => ({ default: m.Report })))
const Stability = lazy(() => import('./pages/Stability').then((m) => ({ default: m.Stability })))
const System = lazy(() => import('./pages/System').then((m) => ({ default: m.System })))
const WipeFiles = lazy(() => import('./pages/WipeFiles').then((m) => ({ default: m.WipeFiles })))
const Workspaces = lazy(() => import('./pages/Workspaces').then((m) => ({ default: m.Workspaces })))

// monochrome bolt: the ⚡ character is drawn as a colour emoji by most fonts
const Bolt = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" d="M13.5 2 4 13.5h6.5L9.5 22 20 9.5h-6.8L13.5 2z" />
  </svg>
)

// monochrome bell: 🔔 is a colour emoji in most fonts
const BellIcon = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" d="M12 22a2.5 2.5 0 0 0 2.45-2h-4.9A2.5 2.5 0 0 0 12 22zm7-6V11a7 7 0 0 0-5.5-6.84V3a1.5 1.5 0 0 0-3 0v1.16A7 7 0 0 0 5 11v5l-2 2v1h18v-1l-2-2z" />
  </svg>
)

const DisplaysIcon = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" fillRule="evenodd" clipRule="evenodd"
      d="M1 4a2 2 0 0 1 2-2h10a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H3a2 2 0 0 1-2-2V4zm2 0h10v8H3V4zm8 11h3a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2h-8a2 2 0 0 1-2-2v-1h2v1h8v-3h-3v-2z" />
  </svg>
)

const WorkspacesIcon = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" d="M3 4h7v7H3V4zm0 9h7v7H3v-7zm9-9h7v7h-7V4zm0 9h7v7h-7v-7z" />
  </svg>
)

// monochrome crescent moon: 🌙 is a colour emoji in most fonts
const NightLightIcon = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" d="M20.7 15.9A8.7 8.7 0 0 1 9.1 4.3a1 1 0 0 0-1.2-1.3A10 10 0 1 0 22 17.1a1 1 0 0 0-1.3-1.2z" />
  </svg>
)

// monochrome chip: 💾 is a colour emoji in most fonts
const ChipIcon = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" d="M12 2C6.48 2 2 6.48 2 12s4.48 10 10 10 10-4.48 10-10S17.52 2 12 2zm0 18c-4.42 0-8-3.58-8-8s3.58-8 8-8 8 3.58 8 8-3.58 8-8 8zm-1-13h2v6h-2zm0 8h2v2h-2z"/>
  </svg>
)

// monochrome whale: 🐳 is a colour emoji in most fonts
const DockerIcon = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" d="M20 6h-3.6c-.3-.8-.9-1.4-1.6-1.7-.5-.2-1-.2-1.5-.1C11.8 4 10 5.2 9 6.6 8.2 5.4 7 4.5 5.5 4c-.8-.3-1.5-.2-2.1.2C2.6 4.7 1.5 5.9 1 7.2.5 8.5.5 10 1.5 11c.3.3.7.5 1.1.5H2v8H1v2h22v-2h-1v-8h-1.5c.4 0 .8-.2 1.1-.5 1-1 1-2.5.5-3.8zM7 10c0-1.1.9-2 2-2s2 .9 2 2-.9 2-2 2-2-.9-2-2zm10 0c0-1.1.9-2 2-2s2 .9 2 2-.9 2-2 2-2-.9-2-2z"/>
  </svg>
)

// monochrome sparkle: a local AI model
const OmegaAgentIcon = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" d="M12 2l2.2 6.3L20.5 10l-6.3 1.7L12 18l-2.2-6.3L3.5 10l6.3-1.7L12 2zm7 12l1.1 2.9L23 18l-2.9 1.1L19 22l-1.1-2.9L15 18l2.9-1.1L19 14z" />
  </svg>
)

// monochrome file with a cross: wipe files
const WipeIcon = () => (
  <svg viewBox="0 0 24 24" width="1em" height="1em" aria-hidden="true">
    <path fill="currentColor" d="M6 2h8l5 5v13a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2zm7 1.5V8h4.5L13 3.5zM8.2 12.2l1.4-1.4 2.4 2.4 2.4-2.4 1.4 1.4-2.4 2.4 2.4 2.4-1.4 1.4-2.4-2.4-2.4 2.4-1.4-1.4 2.4-2.4-2.4-2.4z" />
  </svg>
)

const PAGES = [
  { id: 'dashboard', label: 'Dashboard', icon: '◉', keywords: 'home overview sensors temperature live stability' },
  { id: 'stability', label: 'Stability mode', icon: '⛨', keywords: 'stability safe workaround freeze crash protect configure preset cool' },
  { id: 'power', label: 'Power & CPU', icon: <Bolt />, keywords: 'silent quiet mode ghz frequency boost watts tdp' },
  { id: 'fans', label: 'Fans', icon: '✱', keywords: 'fan curve rpm noise cooling' },
  { id: 'gpu', label: 'GPU', icon: '▣', keywords: 'nvidia rtx graphics' },
  { id: 'battery', label: 'Battery & Display', icon: '▭', keywords: 'charge limit brightness keyboard backlight screen' },
  { id: 'input', label: 'Input & Keyboard', icon: '⌨', keywords: 'touchpad mouse pointer speed sensitivity keyboard rgb color backlight lighting aura effect' },
  { id: 'displays', label: 'Displays', icon: <DisplaysIcon />, keywords: 'monitor screen resolution arrangement position primary mirror extend hyprland' },
  { id: 'workspaces', label: 'Workspaces', icon: <WorkspacesIcon />, keywords: 'workspace switch move window desktop hyprland' },
  { id: 'nightlight', label: 'Night Light', icon: <NightLightIcon />, keywords: 'blue light filter hyprsunset warm screen color temperature schedule night' },
  { id: 'processes', label: 'Processes', icon: <ChipIcon />, keywords: 'memory ram process top htop clean drop caches' },
  { id: 'docker', label: 'Docker', icon: <DockerIcon />, keywords: 'container docker compose start stop restart logs resources cpu memory' },
  { id: 'omega-agent', label: 'Omo Agent', icon: <OmegaAgentIcon />, keywords: 'omega agent llm ai model qwen cuda setup install local chat gguf' },
  { id: 'wipe', label: 'Wipe files', icon: <WipeIcon />, keywords: 'wipe shred secure delete erase overwrite files folders free space privacy recover recovery ssd drive' },
  { id: 'profiles', label: 'Profiles & backup', icon: '☰', keywords: 'save preset boot startup backup restore export import file reinstall' },
  { id: 'alerts', label: 'Alerts', icon: <BellIcon />, keywords: 'alerts notifications notify desktop popup warning hot temperature crash' },
  { id: 'history', label: 'History & black box', icon: '◷', keywords: 'history chart graph black box recorder crash timeline temperature over time' },
  { id: 'report', label: 'Repair report', icon: '▤', keywords: 'repair report warranty service center pdf print export evidence' },
  { id: 'diagnostics', label: 'Crash diagnostics', icon: '⚠', keywords: 'crash freeze test stress log report history' },
  { id: 'system', label: 'System & warranty', icon: 'ⓘ', keywords: 'serial bios warranty info model' },
] as const
type PageId = (typeof PAGES)[number]['id']

const NAV_SECTIONS: { label: string; pageIds: PageId[] }[] = [
  { label: 'Overview', pageIds: ['dashboard'] },
  { label: 'Power & Performance', pageIds: ['stability', 'power', 'fans', 'gpu'] },
  { label: 'Devices & Display', pageIds: ['battery', 'displays', 'input', 'workspaces', 'nightlight'] },
  { label: 'Containers', pageIds: ['docker'] },
  { label: 'Local AI', pageIds: ['omega-agent'] },
  { label: 'System Resources', pageIds: ['processes'] },
  { label: 'Privacy & Storage', pageIds: ['wipe'] },
  { label: 'Profiles & Automation', pageIds: ['profiles', 'alerts'] },
  { label: 'Diagnostics', pageIds: ['history', 'report', 'diagnostics'] },
  { label: 'System', pageIds: ['system'] },
]

const PAGE_BY_ID = Object.fromEntries(PAGES.map((p) => [p.id, p])) as Record<PageId, (typeof PAGES)[number]>

const GROUP_PAGE: Record<Setting['group'], PageId> = {
  power: 'power', cpu: 'power', gpu: 'gpu', battery: 'battery', display: 'battery',
}

const pageFromHash = (): PageId => {
  const h = location.hash.replace('#/', '').split('?')[0]
  return (PAGES.some((p) => p.id === h) ? h : 'dashboard') as PageId
}

export default function App() {
  const [page, setPage] = useState<PageId>(pageFromHash)
  const { data: settingsData, setData: setSettings, refresh } = usePoll<Setting[]>('/settings', 10000)
  const settings = settingsData ?? []
  const [toasts, setToasts] = useState<Toast[]>([])
  const [search, setSearch] = useState(false)
  const [navOpen, setNavOpen] = useState(false)
  const [device, setDevice] = useState('')

  const go = useCallback((p: string, anchor?: string) => {
    location.hash = `#/${p}`
    setPage(p as PageId)
    setNavOpen(false)
    if (anchor) {
      // the target may only appear once the page has loaded its data - keep looking for a few seconds
      let tries = 0
      const find = () => {
        const el = document.getElementById(anchor)
        if (!el) { if (++tries < 25) setTimeout(find, 150); return }
        el.scrollIntoView({ behavior: 'smooth', block: 'center' })
        el.classList.add('flash')
        setTimeout(() => el.classList.remove('flash'), 1600)
      }
      setTimeout(find, 120)
    } else window.scrollTo({ top: 0 })
  }, [])

  useEffect(() => {
    const onHash = () => setPage(pageFromHash())
    const onKey = (e: KeyboardEvent) => {
      const typing = (e.target as HTMLElement)?.matches?.('input, textarea, select')
      if ((e.key === 'k' && (e.ctrlKey || e.metaKey)) || (e.key === '/' && !typing)) {
        e.preventDefault()
        setSearch(true)
      }
    }
    addEventListener('hashchange', onHash)
    addEventListener('keydown', onKey)
    return () => { removeEventListener('hashchange', onHash); removeEventListener('keydown', onKey) }
  }, [])

  const toast = useCallback((kind: Toast['kind'], text: string) => {
    const id = Date.now() + Math.random()
    setToasts((t) => [...t, { id, kind, text }])
    setTimeout(() => setToasts((t) => t.filter((x) => x.id !== id)), kind === 'error' ? 7000 : 3000)
  }, [])

  useEffect(() => {
    api.get<{ device: string }>('/system').then((d) => setDevice(d.device)).catch(() => {})
  }, [])

  const set = useCallback(async (key: string, value: unknown) => {
    try {
      const updated = await api.post<Setting>(`/settings/${key}`, { value })
      setSettings((all) => (all ?? []).map((s) => (s.key === key ? updated : s)))
      toast('ok', `${updated.label} updated`)
      if (key === 'platform_profile' || key === 'cpu_boost') refresh() // firmware changes related values
      return true
    } catch (e) {
      toast('error', (e as Error).message)
      refresh()
      return false
    }
  }, [refresh, toast])

  const ctx = useMemo(() => ({
    settings, byKey: Object.fromEntries(settings.map((s) => [s.key, s])), refresh, set,
  }), [settings, refresh, set])

  const searchItems = useMemo<SearchItem[]>(() => {
    const items: SearchItem[] = PAGES.map((p) => ({
      id: `page-${p.id}`, title: p.label, hint: 'Page', keywords: p.keywords, run: () => go(p.id),
    }))
    for (const s of settings) {
      items.push({
        id: `set-${s.key}`, title: s.label, hint: `Setting · ${PAGES.find((p) => p.id === GROUP_PAGE[s.group])?.label}`,
        keywords: `${s.help} ${s.keywords.join(' ')} ${s.choices?.join(' ') ?? ''}`,
        run: () => go(GROUP_PAGE[s.group], `setting-${s.key}`),
      })
    }
    const action = (id: string, title: string, keywords: string, fn: () => Promise<unknown>, done: string) =>
      items.push({ id, title, hint: 'Action', keywords, run: () => { fn().then(() => { toast('ok', done); refresh() }).catch((e) => toast('error', e.message)) } })
    action('a-stab-on', 'Turn Stability mode on', 'crash freeze workaround safe cool', () => api.post('/stability', { enabled: true }), 'Stability mode on')
    action('a-stab-off', 'Turn Stability mode off', 'restore normal', () => api.post('/stability', { enabled: false }), 'Stability mode off')
    for (const p of ['Quiet', 'Balanced', 'Performance', 'Gaming', 'Factory defaults'])
      action(`a-prof-${p}`, `Apply ${p} profile`, `profile preset mode ${p === 'Quiet' ? 'silent' : ''} ${p === 'Performance' ? 'turbo' : ''} ${p === 'Gaming' ? 'game games fps best performance max' : ''} reset`,
        () => api.post(`/profiles/${encodeURIComponent(p)}/apply`), `${p} applied`)
    items.push({ id: 'fan-mode', title: 'Fan mode: Default / Stability / Performance', hint: 'Fans', keywords: 'fan default factory stability performance curve noise freeze', run: () => go('fans') })
    items.push({ id: 'factory-reset', title: 'Reset everything to default', hint: 'Dashboard', keywords: 'factory reset default first boot undo restore', run: () => go('dashboard', 'factory-reset') })
    items.push({ id: 'fan-1', title: 'CPU fan curve', hint: 'Fans', keywords: 'fan curve noise rpm', run: () => go('fans', 'fan-1') })
    items.push({ id: 'fan-2', title: 'GPU fan curve', hint: 'Fans', keywords: 'fan curve noise rpm', run: () => go('fans', 'fan-2') })
    items.push({ id: 'pointer-touchpad', title: 'Touchpad speed', hint: 'Input & Keyboard', keywords: 'touchpad pointer sensitivity slow fast', run: () => go('input', 'pointer-touchpad') })
    items.push({ id: 'pointer-mouse', title: 'Mouse speed', hint: 'Input & Keyboard', keywords: 'mouse pointer sensitivity slow fast', run: () => go('input', 'pointer-mouse') })
    items.push({ id: 'keyboard-rgb', title: 'Keyboard lighting color & effect', hint: 'Input & Keyboard', keywords: 'rgb color effect static breathing strobe aura', run: () => go('input', 'keyboard-rgb') })
    items.push({ id: 'hypr-input-lua', title: 'Download Hyprland input.lua', hint: 'Input & Keyboard', keywords: 'hyprland lua export share omarchy config download', run: () => go('input', 'hypr-input-lua') })
    items.push({ id: 'display-canvas', title: 'Arrange displays', hint: 'Displays', keywords: 'monitor screen resolution drag position mirror primary', run: () => go('displays', 'display-canvas') })
    items.push({ id: 'workspace-grid', title: 'Switch or move windows between workspaces', hint: 'Workspaces', keywords: 'workspace window move switch desktop', run: () => go('workspaces', 'workspace-grid') })
    items.push({ id: 'nightlight-page', title: 'Night Light (blue light filter)', hint: 'Night Light', keywords: 'blue light filter hyprsunset warm temperature schedule night', run: () => go('nightlight') })
    action('a-full-once', 'Charge to 100% once', 'battery full trip charge limit 100', () => api.post('/battery/full-once', { enabled: true }), 'Charging to 100% once')
    items.push({ id: 'last-crash', title: 'What happened in the last crash', hint: 'History', keywords: 'black box freeze crash reset recording', run: () => go('history') })
    items.push({ id: 'repair-report', title: 'Make a repair report (PDF)', hint: 'Repair report', keywords: 'asus warranty service center print pdf', run: () => go('report') })
    items.push({ id: 'backup', title: 'Export or import settings (backup)', hint: 'Profiles & backup', keywords: 'backup restore export import file save reinstall distro', run: () => go('profiles', 'backup') })
    items.push({ id: 'alerts-test', title: 'Send a test alert', hint: 'Alerts', keywords: 'notification desktop popup test', run: () => go('alerts') })
    action('a-alerts-on', 'Turn desktop alerts on', 'notifications enable', () => api.post('/alerts', { enabled: true }), 'Desktop alerts on')
    action('a-alerts-off', 'Turn desktop alerts off', 'notifications disable mute silence', () => api.post('/alerts', { enabled: false }), 'Desktop alerts off')
    items.push({ id: 'crash-test', title: 'Run a crash test', hint: 'Diagnostics', keywords: 'stress test freeze cpu ram gpu', run: () => go('diagnostics') })
    items.push({ id: 'processes-page', title: 'Memory processes & clean RAM', hint: 'Processes', keywords: 'memory ram process top htop clean drop caches free', run: () => go('processes') })
    action('a-clean-ram', 'Clean RAM (drop caches)', 'memory ram clean drop caches free', () => api.post('/processes/clean', {}), 'RAM caches dropped')
    items.push({ id: 'docker-page', title: 'Docker containers', hint: 'Docker', keywords: 'container docker compose start stop restart logs resources cpu memory', run: () => go('docker') })
    items.push({ id: 'docker-stats', title: 'Docker resource usage', hint: 'Docker', keywords: 'docker stats cpu memory network disk', run: () => go('docker') })
    items.push({ id: 'omega-agent-setup', title: 'Set up Omo Agent (local AI)', hint: 'Omo Agent', keywords: 'omega agent llm ai model qwen cuda install setup repair reinstall distro', run: () => go('omega-agent') })
    items.push({ id: 'omega-agent-open', title: 'Open Omo Agent', hint: 'Omo Agent', keywords: 'omega agent llm ai chat qwen', run: () => go('omega-agent') })
    items.push({ id: 'wipe-files', title: 'Wipe files securely', hint: 'Wipe files', keywords: 'wipe shred secure delete erase overwrite files folders privacy', run: () => go('wipe') })
    items.push({ id: 'wipe-space', title: 'Wipe free space of a drive', hint: 'Wipe files', keywords: 'wipe free space deleted files recover overwrite drive ssd hdd usb', run: () => go('wipe') })
    return items
  }, [settings, go, toast, refresh])

  const current = PAGES.find((p) => p.id === page)!
  return (
    <SettingsContext.Provider value={ctx}>
      <ToastContext.Provider value={toast}>
        <div className={`app ${navOpen ? 'nav-open' : ''}`}>
          <aside className="nav">
            <div className="brand"><span className="logo">C</span><div><b>CoolPilot</b><small title={device}>{device || '…'}</small></div></div>
            <button className="search-btn" onClick={() => setSearch(true)}>⌕ Search <kbd>Ctrl K</kbd></button>
            <nav>
              {NAV_SECTIONS.map((section) => (
                <Fragment key={section.label}>
                  <h3 className="nav-section-label">{section.label}</h3>
                  {section.pageIds.map((id) => {
                    const p = PAGE_BY_ID[id]
                    return (
                      <a key={p.id} href={`#/${p.id}`} className={p.id === page ? 'active' : ''} onClick={(e) => { e.preventDefault(); go(p.id) }}>
                        <span className="icon">{p.icon}</span>{p.label}
                      </a>
                    )
                  })}
                </Fragment>
              ))}
            </nav>
          </aside>
          <main>
            <header className="topbar">
              <button className="hamburger" onClick={() => setNavOpen((o) => !o)} aria-label="Menu">☰</button>
              <h1>{current.label}</h1>
              <button className="search-btn small" onClick={() => setSearch(true)} aria-label="Search">⌕</button>
            </header>
            <Suspense fallback={null}>
            {page === 'dashboard' && <Dashboard go={go} />}
            {page === 'stability' && <Stability />}
            {page === 'power' && <Power />}
            {page === 'fans' && <Fans />}
            {page === 'gpu' && <Gpu />}
            {page === 'battery' && <Battery />}
            {page === 'input' && <Input />}
            {page === 'displays' && <Displays />}
            {page === 'workspaces' && <Workspaces />}
            {page === 'nightlight' && <NightLight />}
            {page === 'processes' && <Processes />}
            {page === 'docker' && <Docker />}
            {page === 'omega-agent' && <OmegaAgent />}
            {page === 'wipe' && <WipeFiles />}
            {page === 'profiles' && <Profiles />}
            {page === 'alerts' && <Alerts />}
            {page === 'history' && <History />}
            {page === 'report' && <Report />}
            {page === 'diagnostics' && <Diagnostics />}
            {page === 'system' && <System />}
            </Suspense>
          </main>
        </div>
        <SearchPalette items={searchItems} open={search} onClose={() => setSearch(false)} />
        <div className="toasts" aria-live="polite">
          {toasts.map((t) => <div key={t.id} className={`toast ${t.kind}`}>{t.text}</div>)}
        </div>
      </ToastContext.Provider>
    </SettingsContext.Provider>
  )
}
