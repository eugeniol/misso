import type { Catalog } from '../model'
import { numbersOf } from '../model'
import type { Control } from '../types'
import { BUTTON_NAMES, place, slotName } from './layout'

interface Props {
  controls: Control[]
  cat: Catalog
  page: 1 | 2
  selected: number | null
  level: Map<number, 'error' | 'warning'>
  active: Set<number>
  onSelect: (i: number) => void
  onAdd: (type: string) => void
}

const GLYPH = ['●', '▶', '■', 'TAP', '⟲']

/** A picture-like MiniLab 3. Click a control to edit it. */
export function Drawing({ controls, cat, page, selected, level, active, onSelect, onAdd }: Props) {
  const { at } = place(controls)

  const cell = (type: string, n: number, i: number | undefined, shape: React.ReactNode, extra = '') => {
    if (i === undefined)
      return (
        <button key={type + n} className={`ctl empty ${type} ${extra}`} onClick={() => onAdd(type)} title={`Nothing here: add a ${type}`}>
          <span className="shape">{shape}</span>
          <span className="lbl">+ add</span>
          <span className="act">{slotName(type, n)}</span>
        </button>
      )
    const c = controls[i]
    const nums = numbersOf((c.cc ?? c.note) as number | number[])
    const act = cat.byDo.get(c.do)
    return (
      <button
        key={type + n}
        className={['ctl', type, extra, selected === i && 'sel', level.get(i), active.has(i) && 'hit'].filter(Boolean).join(' ')}
        onClick={() => onSelect(i)}
        title={`${slotName(type, n)}: ${c.label} → ${act?.name ?? c.do}`}
      >
        <span className="shape">{shape}</span>
        <span className="lbl">{c.label}</span>
        <span className="act">{act?.name ?? c.do}</span>
        <span className="num">{c.note !== undefined ? 'note' : 'cc'} {nums.join(',') || '—'}</span>
      </button>
    )
  }

  const knobs = at.knob.slice(page === 1 ? 0 : 8, page === 1 ? 8 : 16)
  return (
    <div className="board">
      <div className="area left">
        <div className="screen">misso</div>
        {cell('encoder', 0, at.encoder[0], <span className="enc" />)}
        <div className="transport">
          {at.button.map((i, n) => cell('button', n, i, <span className={'btn b' + n}>{GLYPH[n]}</span>))}
        </div>
      </div>
      <div className="area knobs">
        {knobs.map((i, n) => cell('knob', n + (page === 1 ? 0 : 8), i, <span className="knob-cap" />))}
      </div>
      <div className="area faders">
        {at.fader.map((i, n) => cell('fader', n, i, <span className="track"><span className="cap" /></span>))}
      </div>
      <div className="area strip">
        {cell('strip', 0, at.strip[0], <span className="touch" />)}
      </div>
      <div className="area pads">
        {at.pad.map((i, n) => cell('pad', n, i, <span className="padface" />))}
      </div>
    </div>
  )
}

export { BUTTON_NAMES }
