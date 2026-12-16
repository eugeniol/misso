import type { Catalog } from '../model'
import { MAX_LABEL, sendsOf } from '../model'
import type { Available, Control, Issue, Numbers } from '../types'
import { ActionSelect, IssueList, NumbersInput } from './widgets'

interface Props {
  av: Available
  cat: Catalog
  index: number
  control: Control
  where: string
  issues: Issue[]
  padChannel?: number
  midi: 'off' | 'on' | 'unsupported' | 'error'
  learning: boolean
  onPatch: (patch: Partial<Control>) => void
  onType: (t: string) => void
  onDelete: () => void
  onLearn: (add: boolean) => void
  onClose: () => void
}

export function ControlPanel(p: Props) {
  const { av, cat, control: c, issues } = p
  const key = sendsOf(av, c.type)
  const opt = cat.byDo.get(c.do)
  const has = (f: string) => issues.some((x) => x.field === f && x.level === 'error')
  const fits = opt ? opt.fits.includes(c.type) : true
  const ct = av.control_types[c.type]
  return (
    <aside className="panel">
      <div className="panel-head">
        <h2>{c.label || '(no label)'}</h2>
        <span className="muted">#{p.index + 1} · {p.where}</span>
        <button className="ghost close" onClick={p.onClose} aria-label="Close">✕</button>
      </div>

      <label htmlFor="f-do">Does</label>
      <ActionSelect id="f-do" cat={cat} type={c.type} value={c.do} onChange={(d) => p.onPatch({ do: d })} bad={has('do')} />
      <p className="about">
        <code>{c.do}</code> {opt?.about}
        {!fits && <span className="warnline"> Meant for {opt!.fits.join('/')}; allowed, but a {c.type} may not drive it well.</span>}
      </p>

      <label htmlFor="f-label">Label <span className={'count' + (c.label.length > MAX_LABEL ? ' over' : '')}>{c.label.length}/{MAX_LABEL}</span></label>
      <input id="f-label" className={has('label') ? 'bad' : ''} value={c.label} onChange={(e) => p.onPatch({ label: e.target.value })} />
      <div className="oled" title="How the synth's display shows it (first 15 characters)">{c.label.slice(0, MAX_LABEL) || ' '}</div>

      <div className="row2">
        <div>
          <label htmlFor="f-type">Type</label>
          <select id="f-type" value={c.type} onChange={(e) => p.onType(e.target.value)}>
            {!(c.type in av.control_types) && <option value={c.type}>{c.type} (unknown)</option>}
            {Object.keys(av.control_types).map((t) => <option key={t}>{t}</option>)}
          </select>
        </div>
        <div>
          <label htmlFor="f-num">{key === 'cc' ? 'CC number(s)' : `Note(s), channel ${p.padChannel ?? '?'}`}</label>
          <NumbersInput id="f-num" value={c[key] as Numbers} onChange={(v) => p.onPatch({ [key]: v })} bad={has(key)} />
        </div>
      </div>
      {ct && <p className="about">{ct.about} · sends {ct.sends}, {ct.values}</p>}

      <div className="learn">
        {p.midi === 'unsupported' ? (
          <span className="muted">MIDI learn needs Web MIDI (Chrome/Edge, https or localhost). Type the numbers instead.</span>
        ) : p.learning ? (
          <>
            <span className="pulse">Move the {c.type} on the MiniLab…</span>
            <button onClick={() => p.onLearn(false)}>Cancel</button>
          </>
        ) : (
          <>
            <button onClick={() => p.onLearn(false)} title="Replace the numbers with what the controller sends">Learn</button>
            <button onClick={() => p.onLearn(true)} title="Add the number to the list (e.g. the same knob in DAW mode)">Learn + add</button>
          </>
        )}
      </div>

      <IssueList issues={issues} />

      <button className="danger" onClick={p.onDelete}>Remove control</button>
    </aside>
  )
}
