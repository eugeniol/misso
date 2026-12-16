import { useEffect, useState } from 'react'
import type { Catalog, ActionOption } from '../model'
import type { Issue, Numbers } from '../types'
import { numbersOf } from '../model'

/** "74, 14" <-> 74 | [74, 14]. Keeps a draft while the text is not valid. */
export function NumbersInput({ value, onChange, bad, id }: { value: Numbers | undefined; onChange: (v: Numbers) => void; bad?: boolean; id?: string }) {
  const text = numbersOf(value).join(', ')
  const [draft, setDraft] = useState(text)
  const [invalid, setInvalid] = useState(false)
  useEffect(() => { setDraft(text); setInvalid(false) }, [text])
  return (
    <input
      id={id}
      className={'nums' + (bad || invalid ? ' bad' : '')}
      inputMode="numeric"
      value={draft}
      placeholder="e.g. 74, 14"
      title="One number, or several separated by commas"
      onChange={(e) => {
        const t = e.target.value
        setDraft(t)
        const parts = t.split(/[\s,]+/).filter(Boolean)
        if (!parts.every((x) => /^\d+$/.test(x))) { setInvalid(true); return }
        setInvalid(false)
        const ns = parts.map(Number)
        onChange(ns.length === 1 ? ns[0] : ns)
      }}
    />
  )
}

function grouped(cat: Catalog, opts: ActionOption[]) {
  return cat.groupOrder
    .map((g) => [g, opts.filter((o) => o.group === g)] as const)
    .filter(([, os]) => os.length)
}

/** Every action from available.json; ones that fit the control type first. */
export function ActionSelect({ cat, type, value, onChange, bad, id }: { cat: Catalog; type: string; value: string; onChange: (d: string) => void; bad?: boolean; id?: string }) {
  const fit = cat.options.filter((o) => o.fits.includes(type))
  const other = cat.options.filter((o) => !o.fits.includes(type))
  return (
    <select id={id} className={bad ? 'bad' : ''} value={value} onChange={(e) => onChange(e.target.value)}>
      {!cat.byDo.has(value) && <option value={value}>{value || '(none)'} — unknown</option>}
      {grouped(cat, fit).map(([g, os]) => (
        <optgroup key={g} label={cat.groupName(g)}>
          {os.map((o) => <option key={o.do} value={o.do}>{o.name}</option>)}
        </optgroup>
      ))}
      {grouped(cat, other).map(([g, os]) => (
        <optgroup key={'x' + g} label={`${cat.groupName(g)} (doesn't usually fit a ${type})`}>
          {os.map((o) => <option key={o.do} value={o.do}>{o.name} ✱</option>)}
        </optgroup>
      ))}
    </select>
  )
}

export function IssueList({ issues, onPick }: { issues: Issue[]; onPick?: (i: Issue) => void }) {
  if (!issues.length) return null
  return (
    <ul className="issues">
      {issues.map((x, k) => (
        <li key={k} className={x.level} onClick={onPick ? () => onPick(x) : undefined}>
          <span className="tag">{x.level === 'error' ? 'error' : 'warn'}</span> {x.msg}
        </li>
      ))}
    </ul>
  )
}

export function worst(issues: Issue[]): '' | 'error' | 'warning' {
  return issues.some((x) => x.level === 'error') ? 'error' : issues.length ? 'warning' : ''
}
