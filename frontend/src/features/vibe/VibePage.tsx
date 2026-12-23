import { useState } from 'react'
import { api } from '../../shared/api/client'
import { usePoll, useToast } from '../../shared/hooks'
import { Badge, Button, Card, Modal, Toggle } from '../../shared/components'
import type { VibeStatus } from './types'
import vibeIcon from './vibe.svg'

export function VibePage() {
  const { data: st, error, refresh } = usePoll<VibeStatus>('/vibe', 2000)
  const toast = useToast()
  const [typed, setTyped] = useState<string | null>(null) // null: the folder Vibe uses now
  const [icon, setIcon] = useState(true)
  const [source, setSource] = useState(true)
  const [confirm, setConfirm] = useState(false)
  const [busy, setBusy] = useState(false)

  if (!st) return <div className="page"><Card><p className="muted">{error ?? 'Loading…'}</p></Card></div>

  const running = st.setup === 'running'
  const app = st.app
  const folder = typed ?? st.folder
  const act = async (fn: () => Promise<unknown>, ok: string) => {
    setBusy(true)
    try { await fn(); toast('ok', ok); await refresh() } catch (e) { toast('error', (e as Error).message) } finally { setBusy(false) }
  }
  const setUp = () => act(() => api.post('/vibe/setup', { folder, folder_icon: icon, source }), 'Setup opened in a terminal')
  const remove = () => {
    setConfirm(false)
    void act(() => api.post('/vibe/remove', {}), 'Vibe is removed. Your projects stay where they are.')
  }
  const yesNo = (label: string, on: boolean) => <Badge tone={on ? 'good' : 'warn'}>{label}: {on ? 'yes' : 'no'}</Badge>

  return (
    <div className="page">
      <Card>
        <div className="vibe-head">
          <img src={vibeIcon} alt="" width={48} height={48} />
          <div>
            <h2>Vibe {running ? <Badge tone="warn">setting up…</Badge>
              : st.setup === 'failed' ? <Badge tone="bad">last setup failed</Badge>
              : app ? <Badge tone="good">installed</Badge>
              : <Badge tone="info">not set up</Badge>}</h2>
            <p className="muted">A desktop app for your code projects: all your GitHub repositories, cloned into one folder.</p>
          </div>
        </div>
        <div className="row wrap">
          {yesNo('Vibe folder', st.folder_exists)}
          {yesNo('Folder icon', st.folder_icon)}
          {yesNo('Git', st.git)}
          {yesNo('GitHub CLI', st.gh)}
          <Badge tone={st.account ? 'good' : 'info'}>GitHub account: {st.account ? `connected as ${st.account}` : 'not connected'}</Badge>
          {yesNo('Vibe app', !!app)}
        </div>
      </Card>

      <Card title="Set up or repair" subtitle="Opens a terminal so it can ask for your password. Safe to run again: it only does what is missing.">
        <div className="setting-row">
          <div className="setting-text">
            <label htmlFor="vibe-folder">Vibe folder</label>
            <p className="muted">New clones go here. An existing folder is kept as it is.</p>
          </div>
          <div className="vibe-value">
            <input id="vibe-folder" value={folder} disabled={running} spellCheck={false} onChange={(e) => setTyped(e.target.value)} />
          </div>
        </div>
        <div className="setting-row">
          <div className="setting-text">
            <label>Folder icon</label>
            <p className="muted">
              Shows the Vibe icon in your file manager. {st.file_managers.length
                ? `Found on this computer: ${st.file_managers.join(', ')}.` : 'No file manager Vibe knows was found on this computer.'}
            </p>
          </div>
          <div className="vibe-value"><Toggle checked={icon} onChange={setIcon} disabled={running} label="Folder icon" /></div>
        </div>
        <div className="setting-row">
          <div className="setting-text">
            <label>GitHub CLI</label>
            <p className="muted">Needed to sign in and clone. Installed with your package manager if it is missing.</p>
          </div>
          <div className="vibe-value muted">{st.gh ? 'Installed' : 'Will be installed'}</div>
        </div>
        <div className="setting-row">
          <div className="setting-text">
            <label>Vibe app</label>
            <p className="muted">
              Downloaded from github.com/ahmad-el-abdallah/vibe and added to your app menu. Runs with <code>{app?.command ?? 'vibe'}</code> in a terminal.
            </p>
          </div>
          <div className="vibe-value muted">{app ? `Version ${app.version || 'unknown'}, ${(app.bytes / 1e6).toFixed(1)} MB` : 'Will be installed'}</div>
        </div>
        <div className="setting-row">
          <div className="setting-text">
            <label>Vibe's own code</label>
            <p className="muted">
              {st.source ? 'It is in ~/Documents/vibe and stays as it is.' : 'Also keep the code in ~/Documents/vibe, to read or change it.'}
            </p>
          </div>
          <div className="vibe-value">
            {st.source ? <span className="muted">Already there</span>
              : <Toggle checked={source} onChange={setSource} disabled={running} label="Vibe's own code" />}
          </div>
        </div>
        <div className="row wrap vibe-actions">
          <Button kind="primary" disabled={running || busy || !folder.trim()} onClick={() => void setUp()}>
            {running ? 'Setup running…' : app ? 'Repair or update' : 'Set up Vibe'}
          </Button>
          <Button disabled={!app || busy} title={app ? undefined : 'Set up Vibe first'} onClick={() => void act(() => api.post('/vibe/open', {}), 'Opening Vibe')}>Open Vibe</Button>
          <Button disabled={!app || running || busy} title={app ? 'Your projects stay' : 'Vibe is not installed'} onClick={() => setConfirm(true)}>Remove</Button>
        </div>
        {st.setup === 'failed' && (
          <p className="banner bad" style={{ marginTop: 12 }}>The last setup did not finish. The log below says why. Then try again.</p>
        )}
      </Card>

      {!!st.log_tail.length && (
        <Card title={running ? 'Setup' : 'Last setup'}>
          <pre className="console">{st.log_tail.join('\n')}</pre>
        </Card>
      )}

      {confirm && (
        <Modal
          title="Remove Vibe?"
          onClose={() => setConfirm(false)}
          actions={<>
            <Button onClick={() => setConfirm(false)}>Cancel</Button>
            <Button kind="danger" onClick={remove}>Remove Vibe</Button>
          </>}
        >
          <p>This removes the app, its menu entry and its icons. <b>Your projects stay</b>: nothing in {st.folder} is touched.</p>
          <p className="muted">Git, the GitHub CLI and your GitHub sign-in stay too.</p>
        </Modal>
      )}
    </div>
  )
}
