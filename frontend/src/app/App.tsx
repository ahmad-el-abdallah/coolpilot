import { Fragment, Suspense, useCallback, useEffect, useMemo, useState } from 'react'
import { api } from '../shared/api/client'
import type { Setting } from '../shared/api/types'
import { SettingsContext, ToastContext, usePoll, type Toast } from '../shared/hooks'
import { NAV_SECTIONS, PAGE_BY_ID, pageFromHash, type Go, type PageId } from './pages'
import { buildSearchItems } from './searchItems'
import { SearchPalette } from './SearchPalette'

export default function App() {
  const [page, setPage] = useState<PageId>(pageFromHash)
  const { data: settingsData, setData: setSettings, refresh } = usePoll<Setting[]>('/settings', 10000)
  const settings = settingsData ?? []
  const [toasts, setToasts] = useState<Toast[]>([])
  const [search, setSearch] = useState(false)
  const [navOpen, setNavOpen] = useState(false)
  const [device, setDevice] = useState('')

  const go = useCallback<Go>((p, anchor) => {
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

  const searchItems = useMemo(() => buildSearchItems({ settings, go, toast, refresh }), [settings, go, toast, refresh])

  const { label, Page } = PAGE_BY_ID[page]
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
              <h1>{label}</h1>
              <button className="search-btn small" onClick={() => setSearch(true)} aria-label="Search">⌕</button>
            </header>
            <Suspense fallback={null}>
              <Page go={go} />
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
