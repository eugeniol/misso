import { useCallback, useEffect, useMemo, useRef, useState } from 'react'
import { BundledStore, available as av, pickStore, readLocalFile, type DataStore } from './data/store'
import { buildCatalog, numbersOf, sendsOf, validatePresets, validateSurface } from './model'
import { connectMidi, midiSupported, type MidiConn, type MidiMsg } from './midi'
import type { Control, Issue, Numbers, Presets, Slot, Surface } from './types'
import { Drawing } from './components/Drawing'
import { ControlPanel } from './components/ControlPanel'
import { Table } from './components/Table'
import { PresetsView } from './components/Presets'
import { IssueList } from './components/widgets'
import { place, slotName } from './components/layout'

const cat = buildCatalog(av)
type View = 'board' | 'table' | 'presets'
type MidiState = 'off' | 'on' | 'unsupported' | 'error'

const clone = <T,>(x: T): T => JSON.parse(JSON.stringify(x))

export function App() {
  const store = useRef<DataStore>(pickStore()).current
  const [surface, setSurface] = useState<Surface | null>(null)
  const [presets, setPresets] = useState<Presets | null>(null)
  const [origS, setOrigS] = useState<Surface | null>(null)
  const [origP, setOrigP] = useState<Presets | null>(null)
  const [srcS, setSrcS] = useState(store.label)
  const [srcP, setSrcP] = useState(store.label)
  const [view, setView] = useState<View>(() => (location.hash.slice(1) as View) || 'board')
  const [page, setPage] = useState<1 | 2>(1)
  const [sel, setSel] = useState<number | null>(null)
  const [slot, setSlot] = useState(0)
  const [synced, setSynced] = useState(false)
  const [toast, setToast] = useState('')
  const [showIssues, setShowIssues] = useState(false)
  const fileRef = useRef<HTMLInputElement>(null)

  const say = useCallback((t: string) => { setToast(t); window.setTimeout(() => setToast((x) => (x === t ? '' : x)), 4000) }, [])

  const loadFrom = useCallback(async (st: DataStore) => {
    try {
      const [s, p] = await Promise.all([st.loadSurface(), st.loadPresets()])
      setSurface(s); setOrigS(clone(s)); setPresets(p); setOrigP(clone(p))
      setSrcS(st.label); setSrcP(st.label); setSel(null); setSlot(0)
    } catch (e) { say(`Could not load: ${(e as Error).message}`) }
  }, [say])
  useEffect(() => { loadFrom(store) }, [loadFrom, store])
  useEffect(() => { if (location.hash !== '#' + view) history.replaceState(null, '', '#' + view) }, [view])
  useEffect(() => {
    const h = () => { const v = location.hash.slice(1) as View; if (['board', 'table', 'presets'].includes(v)) setView(v) }
    window.addEventListener('hashchange', h)
    return () => window.removeEventListener('hashchange', h)
  }, [])

  // ------------------------------------------------------------ validation
  const sIssues = useMemo(() => (surface ? validateSurface(surface, av, cat) : []), [surface])
  const pIssues = useMemo(() => (presets ? validatePresets(presets, av, cat) : []), [presets])
  const level = useMemo(() => {
    const m = new Map<number, 'error' | 'warning'>()
    for (const x of sIssues) if (x.control !== undefined && m.get(x.control) !== 'error') m.set(x.control, x.level)
    return m
  }, [sIssues])
  const all = [...sIssues, ...pIssues]
  const nErr = all.filter((x) => x.level === 'error').length
  const nWarn = all.length - nErr
  const dirtyS = !!surface && JSON.stringify(surface) !== JSON.stringify(origS)
  const dirtyP = !!presets && JSON.stringify(presets) !== JSON.stringify(origP)
  useEffect(() => {
    const h = (e: BeforeUnloadEvent) => { if (dirtyS || dirtyP) e.preventDefault() }
    window.addEventListener('beforeunload', h)
    return () => window.removeEventListener('beforeunload', h)
  }, [dirtyS, dirtyP])

  // ------------------------------------------------------------ surface edits
  const patch = useCallback((i: number, p: Partial<Control>) =>
    setSurface((s) => s && { ...s, controls: s.controls.map((c, j) => (j === i ? { ...c, ...p } : c)) }), [])

  const changeType = (i: number, t: string) => setSurface((s) => {
    if (!s) return s
    const c = s.controls[i]
    const oldKey = sendsOf(av, c.type), newKey = sendsOf(av, t)
    let n: Control = { ...c, type: t }
    if (oldKey !== newKey && !(newKey in c)) {
      // rename the number key in place, keeping key order
      n = Object.fromEntries(Object.entries(n).map(([k, v]) => (k === oldKey ? [newKey, v] : [k, v]))) as Control
      if (!(newKey in n)) n[newKey] = []
    }
    return { ...s, controls: s.controls.map((x, j) => (j === i ? n : x)) }
  })

  const addControl = (type: string) => {
    if (!surface) return
    const key = sendsOf(av, type)
    const used = new Set(surface.controls.flatMap((c) => numbersOf(c[key] as Numbers)))
    const start = key === 'note' ? 36 : 20
    let n = start
    while (used.has(n) && n < 128) n++
    if (n > 127) { n = 0; while (used.has(n) && n < 128) n++ }
    const count = surface.controls.filter((c) => c.type === type).length
    const label = `${type[0].toUpperCase()}${type.slice(1)} ${count + 1}`.slice(0, 15)
    const act = cat.options.find((o) => o.fits.includes(type)) ?? cat.options[0]
    const c: Control = { label, type, [key]: n, do: act.do }
    const idx = surface.controls.length
    setSurface({ ...surface, controls: [...surface.controls, c] })
    setSel(idx)
    const pl = place([...surface.controls, c]).at.knob.indexOf(idx)
    if (pl >= 0) setPage(pl < 8 ? 1 : 2)
    say(`Added ${label} (${key} ${n})`)
  }
  const deleteControl = (i: number) => {
    if (!surface || !confirm(`Remove "${surface.controls[i].label}"?`)) return
    setSurface({ ...surface, controls: surface.controls.filter((_, j) => j !== i) })
    setSel(null)
  }
  const moveControl = (i: number, d: -1 | 1) => setSurface((s) => {
    if (!s || i + d < 0 || i + d >= s.controls.length) return s
    const cs = [...s.controls]; [cs[i], cs[i + d]] = [cs[i + d], cs[i]]
    if (sel === i) setSel(i + d)
    return { ...s, controls: cs }
  })

  const placement = useMemo(() => (surface ? place(surface.controls) : null), [surface])
  const where = (i: number) => {
    if (!placement || !surface) return ''
    const type = surface.controls[i]?.type
    const list = (placement.at as Record<string, (number | undefined)[]>)[type]
    const n = list ? list.indexOf(i) : -1
    return n >= 0 ? slotName(type, n) : 'table only'
  }

  // ------------------------------------------------------------ MIDI
  const [midi, setMidi] = useState<MidiState>(midiSupported() ? 'off' : 'unsupported')
  const [midiInfo, setMidiInfo] = useState('')
  const [learn, setLearn] = useState<{ i: number; add: boolean } | null>(null)
  const [follow, setFollow] = useState(true)
  const [active, setActive] = useState<Set<number>>(new Set())
  const [lastMsg, setLastMsg] = useState<MidiMsg | null>(null)
  const conn = useRef<MidiConn | null>(null)
  const st = useRef({ surface, learn, follow, view })
  st.current = { surface, learn, follow, view }
  const hitTimer = useRef(0)

  const onMsg = useCallback((m: MidiMsg) => {
    setLastMsg(m)
    const { surface: s, learn: l, follow: f } = st.current
    if (!s) return
    if (l) {
      const c = s.controls[l.i]
      if (!c) { setLearn(null); return }
      const want = sendsOf(av, c.type)
      if (m.kind !== want) { say(`Got ${m.kind} ${m.number}; a ${c.type} sends ${want}, keep moving it`); return }
      const prev = numbersOf(c[want] as Numbers)
      const next = l.add ? (prev.includes(m.number) ? prev : [...prev, m.number]) : [m.number]
      patch(l.i, { [want]: next.length === 1 ? next[0] : next })
      setLearn(null)
      say(`${c.label}: learned ${want} ${m.number}`)
      return
    }
    const hits: number[] = []
    s.controls.forEach((c, i) => {
      if (m.kind === 'note' && s.pad_channel && m.channel !== s.pad_channel) return
      if (sendsOf(av, c.type) === m.kind && numbersOf(c[m.kind] as Numbers).includes(m.number)) hits.push(i)
    })
    setActive(new Set(hits))
    window.clearTimeout(hitTimer.current)
    hitTimer.current = window.setTimeout(() => setActive(new Set()), 350)
    if (f && hits.length) {
      setSel(hits[0])
      const k = place(s.controls).at.knob.indexOf(hits[0])
      if (k >= 0) setPage(k < 8 ? 1 : 2)
    }
  }, [patch, say])

  const startMidi = async (): Promise<boolean> => {
    if (conn.current) return true
    try {
      conn.current = await connectMidi(onMsg, () => setMidiInfo(conn.current?.inputs().join(', ') || 'no inputs'))
      setMidi('on')
      setMidiInfo(conn.current.inputs().join(', ') || 'no MIDI inputs connected')
      return true
    } catch (e) {
      setMidi(midiSupported() ? 'error' : 'unsupported')
      setMidiInfo((e as Error).message)
      return false
    }
  }
  useEffect(() => () => conn.current?.close(), [])
  const startLearn = async (i: number, add: boolean) => {
    if (learn && learn.i === i) { setLearn(null); return }
    if (await startMidi()) setLearn({ i, add })
  }

  // ------------------------------------------------------------ files
  const openFiles = async (files: FileList | null) => {
    for (const f of Array.from(files ?? [])) {
      try {
        const r = await readLocalFile(f)
        if (r.kind === 'surface') { setSurface(r.data); setOrigS(clone(r.data)); setSrcS(f.name); setSel(null) }
        else { setPresets(r.data); setOrigP(clone(r.data)); setSrcP(f.name); setSlot(0) }
        say(`Opened ${f.name} as ${r.kind}.json`)
      } catch (e) { say((e as Error).message) }
    }
    if (fileRef.current) fileRef.current.value = ''
  }
  const exportOne = async (which: 'surface' | 'presets') => {
    const issues = which === 'surface' ? sIssues : pIssues
    const errs = issues.filter((x) => x.level === 'error')
    if (errs.length && !confirm(`${which}.json has ${errs.length} error(s); the board may reject it:\n\n- ${errs.slice(0, 8).map((x) => x.msg).join('\n- ')}${errs.length > 8 ? '\n…' : ''}\n\nExport anyway?`)) return
    try {
      const msg = which === 'surface' ? await store.saveSurface(surface!) : await store.savePresets(presets!)
      say(msg)
    } catch (e) { say(`Save failed: ${(e as Error).message}`) }
  }

  const pickIssue = (x: Issue) => {
    if (x.control !== undefined) { setSel(x.control); setView('board'); const k = placement?.at.knob.indexOf(x.control) ?? -1; if (k >= 0) setPage(k < 8 ? 1 : 2) }
    else if (x.slot !== undefined) { setSlot(x.slot); setView('presets') }
    setShowIssues(false)
  }

  // on a phone the panel sits under the drawing: bring it into view
  useEffect(() => {
    if (sel !== null && view === 'board' && window.matchMedia('(max-width: 900px)').matches)
      document.querySelector('.panel')?.scrollIntoView({ behavior: 'smooth', block: 'start' })
  }, [sel, view])

  if (!surface || !presets) return <div className="loading">Loading…</div>
  const c = sel !== null ? surface.controls[sel] : undefined

  return (
    <div className="app">
      <header>
        <div className="brand"><b>misso</b> <span className="muted">setup</span></div>
        <nav className="tabs">
          {(['board', 'table', 'presets'] as View[]).map((v) => (
            <button key={v} className={view === v ? 'sel' : ''} onClick={() => setView(v)}>
              {v === 'board' ? 'Controls' : v === 'table' ? 'Table' : 'Presets'}
              {(v === 'presets' ? dirtyP : v === 'board' && dirtyS) ? <span className="dot" title="changed" /> : null}
            </button>
          ))}
        </nav>
        <div className="actions">
          <button onClick={() => fileRef.current?.click()} title="Load a surface.json and/or presets.json from disk">Open…</button>
          <input ref={fileRef} type="file" accept=".json,application/json" multiple hidden onChange={(e) => openFiles(e.target.files)} />
          <button className={sIssues.some((x) => x.level === 'error') ? 'warnbtn' : 'primary'} onClick={() => exportOne('surface')}>Export surface.json</button>
          <button className={pIssues.some((x) => x.level === 'error') ? 'warnbtn' : 'primary'} onClick={() => exportOne('presets')}>Export presets.json</button>
          <button className={'badge-btn ' + (nErr ? 'error' : nWarn ? 'warning' : 'ok')} onClick={() => setShowIssues((x) => !x)}>
            {nErr ? `${nErr} error${nErr > 1 ? 's' : ''}` : 'valid'}{nWarn ? ` · ${nWarn} warn` : ''}
          </button>
        </div>
      </header>
      {showIssues && (
        <div className="issue-drawer">
          {all.length ? <IssueList issues={all} onPick={pickIssue} /> : <p className="muted">No problems: both files pass the same checks as check_data.py.</p>}
        </div>
      )}
      <div className="sources muted small">
        surface: {srcS}{dirtyS && ' (changed)'} · presets: {srcP}{dirtyP && ' (changed)'}
        {store instanceof BundledStore && (dirtyS || dirtyP || srcS !== store.label || srcP !== store.label) &&
          <button className="link" onClick={() => confirm('Discard changes and go back to the repo files?') && loadFrom(new BundledStore())}>reset to repo files</button>}
      </div>

      {view !== 'presets' && (
        <div className="midi-bar small">
          {midi === 'unsupported' ? <span className="muted">MIDI learn unavailable here (needs Web MIDI: Chrome/Edge, https or localhost).</span> : midi === 'on' ? (
            <>
              <span className="ok-dot" /> MIDI: {midiInfo}
              {lastMsg && <span className="muted"> · last: {lastMsg.kind} {lastMsg.number} = {lastMsg.value} (ch {lastMsg.channel})</span>}
              <label className="check"><input type="checkbox" checked={follow} onChange={(e) => setFollow(e.target.checked)} /> select what I move</label>
            </>
          ) : (
            <>
              <button onClick={startMidi}>Connect MIDI</button>
              <span className="muted">{midi === 'error' ? midiInfo : 'to learn numbers by moving the MiniLab, and see which control is which'}</span>
            </>
          )}
        </div>
      )}

      <main>
        {view === 'board' && (
          <div className="board-view">
            <div className="board-col">
              <div className="board-tools">
                <div className="seg">
                  <button className={page === 1 ? 'sel' : ''} onClick={() => setPage(1)}>Knobs page 1 <span className="muted small">Arturia mode</span></button>
                  <button className={page === 2 ? 'sel' : ''} onClick={() => setPage(2)}>Page 2 <span className="muted small">DAW mode</span></button>
                </div>
                <AddMenu types={Object.keys(av.control_types)} onAdd={addControl} />
              </div>
              <Drawing controls={surface.controls} cat={cat} page={page} selected={sel} level={level} active={active} onSelect={setSel} onAdd={addControl} />
              {placement && placement.unplaced.length > 0 && (
                <div className="unplaced">
                  <span className="muted small">Not on the drawing (edit in Table too):</span>
                  {placement.unplaced.map((i) => (
                    <button key={i} className={['chip', sel === i && 'sel', level.get(i)].filter(Boolean).join(' ')} onClick={() => setSel(i)}>
                      {surface.controls[i].label} <span className="muted">{surface.controls[i].type}</span>
                    </button>
                  ))}
                </div>
              )}
            </div>
            {c && sel !== null ? (
              <ControlPanel
                av={av} cat={cat} index={sel} control={c} where={where(sel)}
                issues={sIssues.filter((x) => x.control === sel)} padChannel={surface.pad_channel}
                midi={midi} learning={learn?.i === sel}
                onPatch={(p) => patch(sel, p)} onType={(t) => changeType(sel, t)} onDelete={() => deleteControl(sel)}
                onLearn={(add) => startLearn(sel, add)} onClose={() => setSel(null)}
              />
            ) : (
              <aside className="panel hint">
                <h2>Pick a control</h2>
                <p className="muted">Click any knob, fader, pad or button to choose what it does, its label on the synth's display and the CC / note it sends. Red = a problem (duplicate number, label too long); amber = the action doesn't usually suit that kind of control.</p>
                <p className="muted">Knobs send different CCs in the MiniLab's Arturia and DAW modes: those are page 1 and page 2.</p>
              </aside>
            )}
          </div>
        )}
        {view === 'table' && (
          <>
            <Table
              av={av} cat={cat} surface={surface} issues={sIssues} selected={sel} where={where}
              learning={learn?.i ?? null} midiOk={midi !== 'unsupported'}
              onSelect={setSel} onPatch={patch} onType={changeType} onDelete={deleteControl} onMove={moveControl}
              onLearn={(i) => startLearn(i, false)}
              onSurface={(p) => setSurface((s) => s && { ...s, ...p })}
            />
            <div className="table-foot"><AddMenu types={Object.keys(av.control_types)} onAdd={addControl} /></div>
            <IssueList issues={sIssues} onPick={pickIssue} />
          </>
        )}
        {view === 'presets' && (
          <PresetsView
            av={av} cat={cat} presets={presets} original={origP} issues={pIssues} slot={Math.min(slot, presets.slots.length - 1)}
            synced={synced} onSlot={setSlot} onSynced={setSynced}
            onSet={(i, k, v) => setPresets((p) => p && { ...p, slots: p.slots.map((s, j) => (j === i ? { ...s, [k]: v } : s)) })}
            onReplace={(i, s: Slot) => setPresets((p) => p && { ...p, slots: p.slots.map((x, j) => (j === i ? s : x)) })}
            onDuplicate={(i) => {
              setPresets((p) => {
                if (!p) return p
                const copy: Slot = { ...JSON.parse(JSON.stringify(p.slots[i])), name: `${String(p.slots[i].name ?? '')} 2`.slice(0, 19) }
                return { ...p, slots: [...p.slots.slice(0, i + 1), copy, ...p.slots.slice(i + 1)] }
              })
              setSlot(i + 1)
            }}
            onRemove={(i) => {
              setPresets((p) => p && { ...p, slots: p.slots.filter((_, j) => j !== i) })
              setSlot(Math.max(0, i - 1))
            }}
          />
        )}
      </main>
      {toast && <div className="toast" role="status">{toast}</div>}
    </div>
  )
}

function AddMenu({ types, onAdd }: { types: string[]; onAdd: (t: string) => void }) {
  return (
    <select className="add" value="" onChange={(e) => e.target.value && onAdd(e.target.value)} aria-label="Add a control">
      <option value="">+ Add control…</option>
      {types.map((t) => <option key={t} value={t}>{t}</option>)}
    </select>
  )
}
