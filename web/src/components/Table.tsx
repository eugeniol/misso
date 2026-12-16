import type { Catalog } from '../model'
import { MAX_LABEL, sendsOf } from '../model'
import type { Available, Control, Issue, Numbers, Surface } from '../types'
import { ActionSelect, NumbersInput, worst } from './widgets'

interface Props {
  av: Available
  cat: Catalog
  surface: Surface
  issues: Issue[]
  selected: number | null
  where: (i: number) => string
  learning: number | null
  midiOk: boolean
  onSelect: (i: number) => void
  onPatch: (i: number, patch: Partial<Control>) => void
  onType: (i: number, t: string) => void
  onDelete: (i: number) => void
  onMove: (i: number, d: -1 | 1) => void
  onLearn: (i: number) => void
  onSurface: (patch: Partial<Surface>) => void
}

/** Every control in surface.json, including ones the drawing has no place for. */
export function Table(p: Props) {
  const { av, cat, surface } = p
  return (
    <div className="table-wrap">
      <div className="surface-meta">
        <label>Controller <input value={surface.name ?? ''} onChange={(e) => p.onSurface({ name: e.target.value })} /></label>
        <label>Pad channel <input type="number" min={1} max={16} value={surface.pad_channel ?? ''} onChange={(e) => p.onSurface({ pad_channel: e.target.value === '' ? undefined : Number(e.target.value) })} /></label>
        <span className="muted">{surface.controls.length}/64 controls</span>
      </div>
      <table className="ctable">
        <thead>
          <tr><th>#</th><th>Label</th><th>Type</th><th>CC / note</th><th>Does</th><th>On drawing</th><th></th></tr>
        </thead>
        <tbody>
          {surface.controls.map((c, i) => {
            const mine = p.issues.filter((x) => x.control === i)
            const bad = (f: string) => mine.some((x) => x.field === f && x.level === 'error')
            const key = sendsOf(av, c.type)
            return (
              <tr key={i} className={[worst(mine), p.selected === i && 'sel'].filter(Boolean).join(' ')} onClick={() => p.onSelect(i)}>
                <td className="muted">{i + 1}</td>
                <td>
                  <input className={bad('label') ? 'bad' : ''} value={c.label} maxLength={40} onChange={(e) => p.onPatch(i, { label: e.target.value })} />
                  {c.label.length > MAX_LABEL && <div className="err-small">{c.label.length}/{MAX_LABEL}</div>}
                </td>
                <td>
                  <select value={c.type} onChange={(e) => p.onType(i, e.target.value)}>
                    {!(c.type in av.control_types) && <option value={c.type}>{c.type}?</option>}
                    {Object.keys(av.control_types).map((t) => <option key={t}>{t}</option>)}
                  </select>
                </td>
                <td>
                  <span className="muted small">{key}</span>{' '}
                  <NumbersInput value={c[key] as Numbers} onChange={(v) => p.onPatch(i, { [key]: v })} bad={bad(key)} />
                </td>
                <td><ActionSelect cat={cat} type={c.type} value={c.do} onChange={(d) => p.onPatch(i, { do: d })} bad={bad('do')} /></td>
                <td className="small muted">{p.where(i)}</td>
                <td className="nowrap">
                  {p.midiOk && <button className={'mini' + (p.learning === i ? ' on' : '')} onClick={(e) => { e.stopPropagation(); p.onLearn(i) }} title="MIDI learn">{p.learning === i ? '…' : 'L'}</button>}
                  <button className="mini" onClick={(e) => { e.stopPropagation(); p.onMove(i, -1) }} title="Move up">↑</button>
                  <button className="mini" onClick={(e) => { e.stopPropagation(); p.onMove(i, 1) }} title="Move down">↓</button>
                  <button className="mini danger" onClick={(e) => { e.stopPropagation(); p.onDelete(i) }} title="Remove">✕</button>
                </td>
              </tr>
            )
          })}
        </tbody>
      </table>
    </div>
  )
}
