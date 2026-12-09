import { useState } from 'react'
import { api, type ColibriStatus } from '../api'
import { Badge, Button, Card, Modal, Toggle } from '../components/ui'
import { usePoll, useToast } from '../hooks'

type Tone = 'good' | 'warn' | 'bad' | 'info'

export function Colibri() {
  const { data: st, refresh } = usePoll<ColibriStatus>('/colibri', 2000)
  const toast = useToast()
  const [model, setModel] = useState(true)
  const [cpu, setCpu] = useState(false)
  const [confirm, setConfirm] = useState(false)

  if (!st) return <div className="page"><Card><p className="muted">Loading…</p></Card></div>

  const running = st.setup === 'running'
  const ready = st.engine && st.app && st.model
  const act = async (fn: () => Promise<unknown>, ok?: string) => {
    try { await fn(); if (ok) toast('ok', ok); await refresh() } catch (e) { toast('error', (e as Error).message) }
  }
  const start = () => {
    setConfirm(false)
    void act(() => api.post('/colibri/setup', { model, cpu }), 'Setup opened in a terminal')
  }

  const badge = (label: string, on: boolean, off: Tone = 'warn') => (
    <Badge tone={on ? 'good' : off}>{label}: {on ? 'yes' : 'no'}</Badge>
  )

  return (
    <div className="page">
      <Card
        title={<>Colibri {running && <Badge tone="warn">setting up…</Badge>}
          {!running && st.setup === 'ok' && <Badge tone="good">last setup finished</Badge>}
          {!running && st.setup === 'failed' && <Badge tone="bad">last setup failed</Badge>}</>}
        subtitle="Local LLM engine. Sets up CUDA, builds colibri, optionally downloads the Qwen model, and installs the Colibri window and menu entry."
      >
        <div className="row wrap">
          {badge('NVIDIA driver', st.nvidia, 'info')}
          {badge('CUDA toolkit', st.cuda, st.nvidia ? 'warn' : 'info')}
          {badge('Engine built', st.engine)}
          {badge('Model', st.model)}
          {badge('Colibri app', st.app)}
          <Badge tone={st.service ? 'good' : 'info'}>{st.service ? 'running now' : 'not running'}</Badge>
        </div>
        {!st.installer && (
          <p className="banner info" style={{ marginTop: 12 }}>
            No local installer found: Set up will download it from GitHub (ahmad-el-abdallah/colibri-setup).
          </p>
        )}
      </Card>

      <Card title="Set up or repair" subtitle="Opens a terminal so it can ask for your password. Safe to run again: it only does what is missing.">
        <div className="setting-row">
          <div className="setting-text">
            <label>Download the Qwen4-35B-A3B Uncensored model</label>
            <p className="muted">31 GB from Hugging Face, resumable and checksum-verified. Skipped when it is already there.</p>
          </div>
          <div><Toggle checked={model} onChange={setModel} disabled={running} label="Download the model" /></div>
        </div>
        <div className="setting-row">
          <div className="setting-text">
            <label>CPU only</label>
            <p className="muted">Skip the NVIDIA/CUDA check and build for the CPU.</p>
          </div>
          <div><Toggle checked={cpu} onChange={setCpu} disabled={running} label="CPU only" /></div>
        </div>
        <div className="row">
          <Button kind="primary" disabled={running} onClick={() => setConfirm(true)}>
            {running ? 'Setup running…' : ready ? 'Repair / update' : 'Set up colibri'}
          </Button>
          <Button disabled={!st.app} title={st.app ? undefined : 'Run Set up first'} onClick={() => act(() => api.post('/colibri/open', {}), 'Opening Colibri')}>
            Open Colibri
          </Button>
        </div>
        {st.setup === 'failed' && (
          <p className="banner bad" style={{ marginTop: 12 }}>The last setup did not finish. See the log below, then try again.</p>
        )}
        {!!st.log_tail.length && <pre className="console">{st.log_tail.slice(-14).join('\n')}</pre>}
      </Card>

      {confirm && (
        <Modal
          title="Set up colibri?"
          onClose={() => setConfirm(false)}
          actions={<>
            <Button onClick={() => setConfirm(false)}>Cancel</Button>
            <Button kind="primary" onClick={start}>Open terminal and start</Button>
          </>}
        >
          <p>A terminal window opens on your desktop and runs the installer. It may ask for your password
            (to install packages and CUDA), and the build takes about 10 to 20 minutes.</p>
          {model && <p>It will also download the model (31 GB) if it is not already on this machine.</p>}
        </Modal>
      )}
    </div>
  )
}
