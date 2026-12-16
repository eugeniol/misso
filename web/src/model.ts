// Everything derived from available.json: the action catalog, validation
// (mirrors misso/check_data.py) and real-unit display of 0..127 positions.
import type { Available, Control, Issue, Numbers, Param, Presets, Surface } from './types'

export const MAX_LABEL = 15
export const MAX_NAME = 19
export const MAX_CONTROLS = 64

export function numbersOf(v: Numbers | undefined | null): number[] {
  return v == null ? [] : typeof v === 'number' ? [v] : Array.isArray(v) ? v : []
}

/** One concrete choice for a control's "do", e.g. param:cutoff or wave_a:saw. */
export interface ActionOption {
  do: string
  name: string // short, e.g. "Cutoff" or "Wave A: saw"
  group: string // group id
  fits: string[]
  about?: string
  param?: Param
}

export interface Catalog {
  options: ActionOption[]
  byDo: Map<string, ActionOption>
  groupName: (id: string) => string
  groupOrder: string[]
  movable: Param[] // params moved with 0..127
  waves: string[]
}

export function buildCatalog(av: Available): Catalog {
  const movable = av.params.filter((p) => p.kind !== 'choice')
  const options: ActionOption[] = []
  for (const a of av.actions) {
    const [head, arg = ''] = splitDo(a.do)
    if (arg === '<param>') {
      for (const p of movable)
        options.push({ do: `${head}:${p.id}`, name: p.name, group: p.group, fits: a.fits, about: p.about, param: p })
    } else if (arg.startsWith('<') && Array.isArray(a.args)) {
      for (const x of a.args)
        options.push({ do: `${head}:${x}`, name: `${a.name}: ${x}`, group: a.group ?? 'other', fits: a.fits, about: a.about })
    } else {
      options.push({ do: a.do, name: a.name, group: a.group ?? 'other', fits: a.fits, about: a.about })
    }
  }
  const byDo = new Map(options.map((o) => [o.do, o]))
  const names = new Map(av.groups.map((g) => [g.id, g.name]))
  const wave = av.params.find((p) => p.id === 'wave_a')
  return {
    options,
    byDo,
    groupName: (id) => names.get(id) ?? id,
    groupOrder: [...av.groups.map((g) => g.id), ...new Set(options.map((o) => o.group).filter((g) => !names.has(g)))],
    movable,
    waves: wave?.options ?? [],
  }
}

function splitDo(d: string): [string, string?] {
  const i = d.indexOf(':')
  return i < 0 ? [d] : [d.slice(0, i), d.slice(i + 1)]
}

/** Which key a control type's numbers live in. */
export function sendsOf(av: Available, type: string): 'cc' | 'note' {
  return av.control_types[type]?.sends === 'note' ? 'note' : 'cc'
}

// ---------------------------------------------------------------- validation

export function validateSurface(s: Surface, av: Available, cat: Catalog): Issue[] {
  const out: Issue[] = []
  const types = av.control_types
  const seen: Record<'cc' | 'note', Map<number, string>> = { cc: new Map(), note: new Map() }
  s.controls.forEach((c, i) => {
    const lab = c.label ?? '?'
    if ((c.label ?? '').length > MAX_LABEL)
      out.push({ level: 'error', control: i, field: 'label', msg: `${lab}: label is ${lab.length} characters, the display shows ${MAX_LABEL}` })
    if (!(c.label ?? '').trim()) out.push({ level: 'error', control: i, field: 'label', msg: `control ${i + 1}: empty label` })
    const t = c.type
    if (!(t in types)) out.push({ level: 'error', control: i, field: 'type', msg: `${lab}: type '${t}' is not one of ${Object.keys(types).join(', ')}` })
    const opt = cat.byDo.get(c.do)
    if (!opt) out.push({ level: 'error', control: i, field: 'do', msg: `${lab}: '${c.do}' is not an action in available.json` })
    else if (t in types && !opt.fits.includes(t))
      out.push({ level: 'warning', control: i, field: 'do', msg: `${lab}: '${c.do}' is meant for ${opt.fits.join('/')}, not a ${t}` })
    const want = types[t]?.sends
    if (want && !(want in c)) out.push({ level: 'error', control: i, field: want, msg: `${lab}: a ${t} needs '${want}'` })
    else if (want && numbersOf(c[want] as Numbers).length === 0)
      out.push({ level: 'error', control: i, field: want, msg: `${lab}: no ${want} number` })
    for (const key of ['cc', 'note'] as const) {
      const v = c[key]
      if (v == null) continue
      const ok = typeof v === 'number' || (Array.isArray(v) && v.every((n) => typeof n === 'number'))
      if (!ok) { out.push({ level: 'error', control: i, field: key, msg: `${lab}: ${key} must be a number or a list of numbers` }); continue }
      for (const n of numbersOf(v)) {
        if (!Number.isInteger(n) || n < 0 || n > 127) out.push({ level: 'error', control: i, field: key, msg: `${lab}: ${key} ${n} is outside 0..127` })
        else if (seen[key].has(n)) out.push({ level: 'error', control: i, field: key, msg: `${key} ${n} is used by both ${seen[key].get(n)} and ${lab}` })
        else seen[key].set(n, lab)
      }
    }
  })
  if (s.controls.length > MAX_CONTROLS)
    out.push({ level: 'error', field: 'controls', msg: `${s.controls.length} controls, the firmware holds ${MAX_CONTROLS}` })
  const ch = s.pad_channel
  if (ch !== undefined && !(Number.isInteger(ch) && ch >= 1 && ch <= 16))
    out.push({ level: 'error', field: 'pad_channel', msg: `pad_channel ${ch} must be 1..16` })
  // also flag the first holder of a duplicated number, so both controls show red
  const dupNames = new Set(out.filter((x) => x.msg.includes(' is used by both ')).map((x) => x.msg))
  if (dupNames.size) {
    for (const key of ['cc', 'note'] as const) {
      const firstOwner = new Map<number, number>()
      s.controls.forEach((c, i) => numbersOf(c[key] as Numbers).forEach((n) => { if (!firstOwner.has(n)) firstOwner.set(n, i) }))
      s.controls.forEach((c, i) => numbersOf(c[key] as Numbers).forEach((n) => {
        const j = firstOwner.get(n)!
        if (j !== i && !out.some((x) => x.control === j && x.field === key && x.msg.startsWith(`${key} ${n} `)))
          out.push({ level: 'error', control: j, field: key, msg: `${key} ${n} is also used by ${c.label}` })
      }))
    }
  }
  return out
}

export function validatePresets(p: Presets, av: Available, cat: Catalog): Issue[] {
  const out: Issue[] = []
  const movable = new Map(cat.movable.map((x) => [x.id, x]))
  const choice = new Map(av.params.filter((x) => x.kind === 'choice').map((x) => [x.id, x]))
  if (p.slots.length < 1 || p.slots.length > 16) out.push({ level: 'error', msg: `presets.json: ${p.slots.length} slots, the board holds 1..16` })
  p.slots.forEach((s, i) => {
    const n = i + 1
    if (typeof s.name !== 'string' || !s.name.trim()) out.push({ level: 'error', slot: i, key: 'name', msg: `slot ${n}: no name` })
    else if (s.name.length > MAX_NAME) out.push({ level: 'error', slot: i, key: 'name', msg: `slot ${n}: name is ${s.name.length} characters, max ${MAX_NAME}` })
    for (const [k, v] of Object.entries(s)) {
      if (k === 'name') continue
      const ch = choice.get(k)
      if (ch) {
        if (!ch.options?.includes(v as string)) out.push({ level: 'error', slot: i, key: k, msg: `slot ${n}: ${k} '${v}' is not one of ${ch.options?.join(', ')}` })
      } else if (!movable.has(k)) out.push({ level: 'error', slot: i, key: k, msg: `slot ${n}: unknown param '${k}'` })
      else if (!(Number.isInteger(v) && (v as number) >= 0 && (v as number) <= 127))
        out.push({ level: 'error', slot: i, key: k, msg: `slot ${n}: ${k} = ${v}, must be 0..127` })
    }
    for (const m of cat.movable)
      if (!(m.id in s)) out.push({ level: 'warning', slot: i, key: m.id, msg: `slot ${n}: no '${m.id}', uses the default ${m.default}` })
  })
  return out
}

// ------------------------------------------------------------------- display

function num(x: number): string {
  const a = Math.abs(x)
  const d = a >= 100 ? 0 : a >= 10 ? 1 : a >= 1 ? 2 : a === 0 ? 0 : 2
  const t = x.toFixed(d)
  return t.includes('.') ? t.replace(/0+$/, '').replace(/\.$/, '') : t
}

function stepOf(v: number, steps: string[]): string {
  const i = Math.min(steps.length - 1, Math.max(0, Math.floor((v * steps.length) / 128)))
  return steps[i]
}

/** Real-unit text for position v (0..127) of a param. */
export function formatValue(p: Param, v: number, synced = false): string {
  const d = p.display
  if (!d) return String(v)
  if (d.off_at_zero && v === 0) return 'off'
  if (synced && d.synced_steps?.length) return stepOf(v, d.synced_steps)
  const from = d.from ?? 0
  const to = d.to ?? 127
  const unit = d.unit ? ` ${d.unit}` : ''
  switch (d.type) {
    case 'linear': {
      const x = d.signed && v === 64 ? 0 : from + ((to - from) * v) / 127  // middle = exactly the shared setting
      const sign = d.signed && x > 0.005 ? '+' : ''
      return sign + num(Math.abs(x) < 0.005 ? 0 : x) + (d.unit === '%' ? '%' : unit)
    }
    case 'exp': return num(from * Math.pow(to / from, v / 127)) + unit
    case 'percent': return `${Math.round((to * v) / 127)}%`
    case 'steps': return d.steps?.length ? stepOf(v, d.steps) : String(v)
    default: return String(v)
  }
}
