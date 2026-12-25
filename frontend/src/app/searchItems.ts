import { api } from '../shared/api/client'
import type { Setting } from '../shared/api/types'
import type { Toast } from '../shared/hooks'
import { PAGES, type Go, type PageId } from './pages'
import type { SearchItem } from './SearchPalette'

/** Which page shows the settings of each group. */
const GROUP_PAGE: Record<Setting['group'], PageId> = {
  power: 'power', cpu: 'power', gpu: 'gpu', battery: 'battery', display: 'battery',
}

/** Everything Ctrl+K finds: the pages, every setting, and the actions. */
export function buildSearchItems({ settings, go, toast, refresh }: {
  settings: Setting[]; go: Go; toast: (kind: Toast['kind'], text: string) => void; refresh: () => Promise<void>
}): SearchItem[] {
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
  items.push({ id: 'display-canvas', title: 'Arrange displays', hint: 'Displays', keywords: 'monitor screen resolution refresh rate scale orientation drag position mirror duplicate extend second main primary project', run: () => go('displays', 'display-canvas') })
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
  items.push({ id: 'vibe-setup', title: 'Set up or repair Vibe', hint: 'Set up Vibe', keywords: 'vibe code projects development github git repositories clone install update folder icon', run: () => go('vibe') })
  action('vibe-open', 'Open Vibe', 'vibe code projects github repositories', () => api.post('/vibe/open', {}), 'Opening Vibe')
  items.push({ id: 'omega-agent-setup', title: 'Set up Omo Agent (local AI)', hint: 'Omo Agent', keywords: 'omega agent llm ai model qwen cuda install setup repair reinstall distro', run: () => go('omega-agent') })
  items.push({ id: 'omega-agent-open', title: 'Open Omo Agent', hint: 'Omo Agent', keywords: 'omega agent llm ai chat qwen', run: () => go('omega-agent') })
  items.push({ id: 'wipe-files', title: 'Wipe files securely', hint: 'Wipe files', keywords: 'wipe shred secure delete erase overwrite files folders privacy', run: () => go('wipe') })
  items.push({ id: 'wipe-space', title: 'Wipe free space of a drive', hint: 'Wipe files', keywords: 'wipe free space deleted files recover overwrite drive ssd hdd usb', run: () => go('wipe') })
  return items
}
