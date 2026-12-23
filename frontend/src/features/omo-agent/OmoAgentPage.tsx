import { useState } from 'react'
import { api } from '../../shared/api/client'
import { usePoll, useToast } from '../../shared/hooks'
import { Badge, Button, Card, Modal, Segmented, Toggle } from '../../shared/components'
import type { OmoAgentStatus, OmoAgentVariant } from './types'

type Tone = 'good' | 'warn' | 'bad' | 'info'

// The installer's model choices (install.sh --model). Speeds were measured on this laptop (RTX 4060 8 GB, 16 GB RAM).
const VARIANTS: OmoAgentVariant[] = ['fast', 'quality', 'both', 'none']
const VARIANT_LABELS: Record<OmoAgentVariant, string> = { fast: 'Fast', quality: 'Quality', both: 'Both', none: 'No model' }
const VARIANT_GB: Record<OmoAgentVariant, number> = { fast: 24, quality: 31, both: 44, none: 0 }
const DIFFERENCES: { v: OmoAgentVariant; quant: string; download: string; speed: string; quality: string }[] = [
  { v: 'fast', quant: 'IQ2_XS', download: '24 GB', speed: 'about 31 tok/s', quality: 'slightly lower' },
  { v: 'quality', quant: 'IQ3_S', download: '31 GB', speed: 'about 11 tok/s', quality: 'best' },
  { v: 'both', quant: 'both', download: '44 GB (one 11.5 GB file is shared)', speed: 'switch in the app', quality: 'your pick' },
]

function gb(n: number | null) {
  return n == null ? '' : `${(n / 1e9).toFixed(1)} GB`
}

export function OmoAgentPage() {
  const { data: st, refresh } = usePoll<OmoAgentStatus>('/omega-agent', 2000)
  const toast = useToast()
  const [variant, setVariant] = useState<OmoAgentVariant>('fast')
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
    void act(() => api.post('/omega-agent/setup', { variant, cpu }), 'Setup opened in a terminal')
  }
  const makeDefault = (path: string, name: string) =>
    act(() => api.post('/omega-agent/default', { path }),
      st.service ? `${name} is the default: it loads the next time Omo Agent starts` : `${name} is the default`)

  const badge = (label: string, on: boolean, off: Tone = 'warn') => (
    <Badge tone={on ? 'good' : off}>{label}: {on ? 'yes' : 'no'}</Badge>
  )

  return (
    <div className="page">
      <Card
        title={<>Omo Agent {running && <Badge tone="warn">setting up…</Badge>}
          {!running && st.setup === 'ok' && <Badge tone="good">last setup finished</Badge>}
          {!running && st.setup === 'failed' && <Badge tone="bad">last setup failed</Badge>}</>}
        subtitle="Local LLM engine. Sets up CUDA, builds Omo Agent, optionally downloads a Qwen model, and installs the Omo Agent window and menu entry."
      >
        <div className="row wrap">
          {badge('NVIDIA driver', st.nvidia, 'info')}
          {badge('CUDA toolkit', st.cuda, st.nvidia ? 'warn' : 'info')}
          {badge('Engine built', st.engine)}
          {badge('Default model', st.model)}
          {badge('Omo Agent app', st.app)}
          <Badge tone={st.service ? 'good' : 'info'}>{st.service ? 'running now' : 'not running'}</Badge>
        </div>
        {!st.installer && (
          <p className="banner info" style={{ marginTop: 12 }}>
            No local installer found: Set up will download it from GitHub (ahmad-el-abdallah/omo-agent).
          </p>
        )}
      </Card>

      <Card title="Models" subtitle="Installed in ~/omo-models. The default is the one the Omo Agent window opens with; switch any time in the window's model picker.">
        {st.models.length === 0 ? (
          <p className="muted">No model installed yet: pick one under Set up below.</p>
        ) : (
          <table className="table">
            <thead><tr><th>Model</th><th>Size</th><th></th><th></th></tr></thead>
            <tbody>
              {st.models.map((m) => (
                <tr key={m.path}>
                  <td title={m.path}>{m.name}</td>
                  <td className="muted">{gb(m.bytes)}</td>
                  <td>
                    <div className="row wrap">
                      {m.default && <Badge tone="good">default</Badge>}
                      {m.running && <Badge tone="info">running now</Badge>}
                    </div>
                  </td>
                  <td style={{ textAlign: 'right' }}>
                    {!m.default && <Button size="sm" onClick={() => makeDefault(m.path, m.name)}>Make default</Button>}
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        )}
      </Card>

      <Card title="Set up or repair" subtitle="Opens a terminal so it can ask for your password. Safe to run again: it only does what is missing.">
        <div className="setting-row">
          <div className="setting-text">
            <label>Qwen4-35B-A3B Uncensored model to download</label>
            <p className="muted">From Hugging Face, resumable and checksum-verified. A model already on disk is left untouched.</p>
          </div>
          <div>
            <Segmented value={variant} options={VARIANTS} labels={VARIANT_LABELS} onChange={setVariant} disabled={running} />
          </div>
        </div>
        <table className="table" style={{ marginBottom: 12 }}>
          <thead><tr><th></th><th>Quant</th><th>Download</th><th>Speed on this laptop</th><th>Quality</th></tr></thead>
          <tbody>
            {DIFFERENCES.map((d) => (
              <tr key={d.v} style={variant === d.v ? { fontWeight: 600 } : undefined}>
                <td>{VARIANT_LABELS[d.v]}</td><td>{d.quant}</td><td>{d.download}</td><td>{d.speed}</td><td>{d.quality}</td>
              </tr>
            ))}
          </tbody>
        </table>
        <div className="setting-row">
          <div className="setting-text">
            <label>CPU only</label>
            <p className="muted">Skip the NVIDIA/CUDA check and build for the CPU.</p>
          </div>
          <div><Toggle checked={cpu} onChange={setCpu} disabled={running} label="CPU only" /></div>
        </div>
        <div className="row">
          <Button kind="primary" disabled={running} onClick={() => setConfirm(true)}>
            {running ? 'Setup running…' : ready ? 'Repair / update' : 'Set up Omo Agent'}
          </Button>
          <Button disabled={!st.app} title={st.app ? undefined : 'Run Set up first'} onClick={() => act(() => api.post('/omega-agent/open', {}), 'Opening Omo Agent')}>
            Open Omo Agent
          </Button>
        </div>
        {st.setup === 'failed' && (
          <p className="banner bad" style={{ marginTop: 12 }}>The last setup did not finish. See the log below, then try again.</p>
        )}
        {!!st.log_tail.length && <pre className="console">{st.log_tail.slice(-14).join('\n')}</pre>}
      </Card>

      {confirm && (
        <Modal
          title="Set up Omo Agent?"
          onClose={() => setConfirm(false)}
          actions={<>
            <Button onClick={() => setConfirm(false)}>Cancel</Button>
            <Button kind="primary" onClick={start}>Open terminal and start</Button>
          </>}
        >
          <p>A terminal window opens on your desktop and runs the installer. It may ask for your password
            (to install packages and CUDA), and the build takes about 10 to 20 minutes.</p>
          {variant === 'none'
            ? <p>No model will be downloaded.</p>
            : <p>It will also download the <b>{VARIANT_LABELS[variant]}</b> model{variant === 'both' ? 's' : ''} (up
              to {VARIANT_GB[variant]} GB) unless {variant === 'both' ? 'they are' : 'it is'} already on this machine.</p>}
        </Modal>
      )}
    </div>
  )
}
