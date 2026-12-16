import type { Catalog } from '../model'
import { MAX_NAME, formatValue } from '../model'
import type { Available, Issue, Param, Presets, Slot } from '../types'
import { IssueList, worst } from './widgets'

interface Props {
  av: Available
  cat: Catalog
  presets: Presets
  original: Presets | null
  issues: Issue[]
  slot: number
  synced: boolean
  onSlot: (i: number) => void
  onSynced: (b: boolean) => void
  onSet: (slot: number, key: string, value: unknown) => void
  onReplace: (slot: number, s: Slot) => void
  onDuplicate: (slot: number) => void
  onRemove: (slot: number) => void
}

export const MAX_SLOTS = 16  // the board holds 1..16 (NUM_SLOTS in conf.h)

export function PresetsView(p: Props) {
  const { av, cat, presets } = p
  const s = presets.slots[p.slot]
  const choices = av.params.filter((x) => x.kind === 'choice')
  const mine = p.issues.filter((x) => x.slot === p.slot)
  const bad = (k: string) => mine.some((x) => x.key === k && x.level === 'error')

  const defaults = (): Slot => {
    const out: Slot = { ...s }
    for (const c of choices) out[c.id] = c.default
    for (const m of cat.movable) out[m.id] = m.default
    return out
  }
  const orig = p.original?.slots[p.slot]

  return (
    <div className="presets">
      <nav className="slots">
        {presets.slots.map((x, i) => (
          <button key={i} className={[i === p.slot && 'sel', worst(p.issues.filter((y) => y.slot === i && y.level === 'error'))].filter(Boolean).join(' ')} onClick={() => p.onSlot(i)}>
            <b>{i + 1}</b> {String(x.name ?? '')}
          </button>
        ))}
      </nav>
      {!s ? <p className="muted">No slots in presets.json.</p> : (
        <div className="slot">
          <div className="slot-head">
            <label className="grow">Name <span className={'count' + (String(s.name ?? '').length > MAX_NAME ? ' over' : '')}>{String(s.name ?? '').length}/{MAX_NAME}</span>
              <input className={bad('name') ? 'bad' : ''} value={String(s.name ?? '')} onChange={(e) => p.onSet(p.slot, 'name', e.target.value)} />
            </label>
            {choices.map((c) => (
              <label key={c.id}>{c.name}
                <select className={bad(c.id) ? 'bad' : ''} value={String(s[c.id] ?? c.default)} onChange={(e) => p.onSet(p.slot, c.id, e.target.value)}>
                  {s[c.id] !== undefined && !c.options?.includes(String(s[c.id])) && <option>{String(s[c.id])}</option>}
                  {c.options?.map((o) => <option key={o}>{o}</option>)}
                </select>
              </label>
            ))}
          </div>
          <div className="slot-tools">
            <label className="check"><input type="checkbox" checked={p.synced} onChange={(e) => p.onSynced(e.target.checked)} /> Preview as tempo-synced</label>
            <span className="grow" />
            <button onClick={() => p.onReplace(p.slot, defaults())} title="Every param back to its default from available.json (keeps the name)">Reset slot to defaults</button>
            {orig && <button onClick={() => p.onReplace(p.slot, JSON.parse(JSON.stringify(orig)))} title="Back to this slot as loaded">Revert slot</button>}
            <button disabled={presets.slots.length >= MAX_SLOTS} onClick={() => p.onDuplicate(p.slot)} title={`Copy this slot to a new one after it (up to ${MAX_SLOTS})`}>Duplicate slot</button>
            <button disabled={presets.slots.length <= 1} onClick={() => p.onRemove(p.slot)} title="Delete this slot; the ones after it move up a number">Remove slot</button>
          </div>
          <IssueList issues={mine} />
          <div className="groups">
            {av.groups.map((g) => {
              const ps = cat.movable.filter((m) => m.group === g.id)
              if (!ps.length) return null
              return (
                <section key={g.id} className="pgroup">
                  <h3>{g.name}</h3>
                  {ps.map((m) => <ParamRow key={m.id} m={m} v={s[m.id]} synced={p.synced} bad={bad(m.id)} onChange={(v) => p.onSet(p.slot, m.id, v)} />)}
                </section>
              )
            })}
          </div>
        </div>
      )}
    </div>
  )
}

function ParamRow({ m, v, synced, bad, onChange }: { m: Param; v: unknown; synced: boolean; bad: boolean; onChange: (v: number) => void }) {
  const missing = v === undefined
  const val = typeof v === 'number' ? v : Number(m.default)
  const def = Number(m.default)
  const hasSync = !!m.display?.synced_steps?.length
  return (
    <div className={'prow' + (bad ? ' bad' : '')} title={m.about}>
      <div className="pname">
        {m.name}
        {hasSync && <span className="badge" title="Snaps to beats when tempo sync is on">sync</span>}
      </div>
      <input type="range" min={0} max={127} step={1} value={val} onChange={(e) => onChange(Number(e.target.value))}
        style={{ ['--pct' as string]: `${(val / 127) * 100}%` }} aria-label={m.name} />
      <input type="number" className="pnum" min={0} max={127} value={val} onChange={(e) => onChange(Math.max(0, Math.min(127, Math.round(Number(e.target.value) || 0))))} />
      <div className="pval">{formatValue(m, val, synced)}{missing && <span className="muted"> (default)</span>}</div>
      <button className={'mini' + (val === def && !missing ? ' dim' : '')} onClick={() => onChange(def)} title={`Default: ${def} = ${formatValue(m, def, synced)}`}>↺</button>
    </div>
  )
}
