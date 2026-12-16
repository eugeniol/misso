// Thin data layer. Components only talk to a DataStore; today it is the
// bundled files + browser download, later the board's HTTP API
// (GET/PUT /surface.json and /presets.json) can be dropped in.
import availableJson from '../../../data/available.json'
import surfaceJson from '../../../data/surface.json'
import presetsJson from '../../../data/presets.json'
import type { Available, Presets, Surface } from '../types'
import { toFileText } from './format'

export const available = availableJson as unknown as Available

export interface DataStore {
  /** shown in the header */
  readonly label: string
  loadSurface(): Promise<Surface>
  loadPresets(): Promise<Presets>
  saveSurface(s: Surface): Promise<string> // returns a message for the user
  savePresets(p: Presets): Promise<string>
}

const clone = <T,>(x: T): T => JSON.parse(JSON.stringify(x))

export function download(name: string, text: string) {
  const url = URL.createObjectURL(new Blob([text], { type: 'application/json' }))
  const a = document.createElement('a')
  a.href = url
  a.download = name
  document.body.appendChild(a)
  a.click()
  a.remove()
  setTimeout(() => URL.revokeObjectURL(url), 1000)
}

/** Files bundled at build time from misso/data; save = download a file. */
export class BundledStore implements DataStore {
  readonly label = 'files bundled from misso/data'
  async loadSurface() { return clone(surfaceJson) as unknown as Surface }
  async loadPresets() { return clone(presetsJson) as unknown as Presets }
  async saveSurface(s: Surface) { download('surface.json', toFileText(s)); return 'Downloaded surface.json' }
  async savePresets(p: Presets) { download('presets.json', toFileText(p)); return 'Downloaded presets.json' }
}

/** The board's own API (not used yet; untested). */
export class HttpStore implements DataStore {
  constructor(private base = '') {}
  get label() { return `board at ${this.base || location.host}` }
  private async get<T>(path: string): Promise<T> {
    const r = await fetch(this.base + path, { cache: 'no-store' })
    if (!r.ok) throw new Error(`GET ${path}: ${r.status}`)
    return r.json()
  }
  private async put(path: string, body: unknown) {
    const r = await fetch(this.base + path, { method: 'PUT', headers: { 'Content-Type': 'application/json' }, body: toFileText(body as Record<string, unknown>) })
    if (!r.ok) throw new Error(`PUT ${path}: ${r.status}`)
    return `Saved ${path} to the board`
  }
  loadSurface() { return this.get<Surface>('/surface.json') }
  loadPresets() { return this.get<Presets>('/presets.json') }
  saveSurface(s: Surface) { return this.put('/surface.json', s) }
  savePresets(p: Presets) { return this.put('/presets.json', p) }
}

/** ?api (or ?api=http://192.168.4.1) picks the board; default is bundled files. */
export function pickStore(): DataStore {
  const q = new URLSearchParams(location.search)
  return q.has('api') ? new HttpStore(q.get('api') ?? '') : new BundledStore()
}

/** "Open…": read a local file and tell which one it is by its shape. */
export async function readLocalFile(f: File): Promise<{ kind: 'surface'; data: Surface } | { kind: 'presets'; data: Presets }> {
  let data: unknown
  try { data = JSON.parse(await f.text()) } catch (e) { throw new Error(`${f.name}: not valid JSON (${(e as Error).message})`) }
  if (data && typeof data === 'object') {
    const o = data as Record<string, unknown>
    if (Array.isArray(o.controls)) return { kind: 'surface', data: o as Surface }
    if (Array.isArray(o.slots)) return { kind: 'presets', data: o as Presets }
  }
  throw new Error(`${f.name}: neither a surface.json (controls) nor a presets.json (slots)`)
}
