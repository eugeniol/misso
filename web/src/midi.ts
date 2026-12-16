// Web MIDI (Chrome, needs user permission). Everything degrades to "unavailable".

export interface MidiMsg { kind: 'cc' | 'note'; number: number; value: number; channel: number; at: number; input: string }

export const midiSupported = () => typeof navigator !== 'undefined' && 'requestMIDIAccess' in navigator

export interface MidiConn { inputs: () => string[]; close: () => void }

export async function connectMidi(onMsg: (m: MidiMsg) => void, onChange: () => void): Promise<MidiConn> {
  if (!midiSupported()) throw new Error('Web MIDI is not available in this browser (try Chrome or Edge over https or localhost)')
  const access = await navigator.requestMIDIAccess({ sysex: false })
  const handler = (ev: Event) => {
    const e = ev as MIDIMessageEvent
    const d = e.data
    if (!d || d.length < 3) return
    const st = d[0] & 0xf0
    const channel = (d[0] & 0x0f) + 1
    const input = (e.target as MIDIInput)?.name ?? ''
    if (st === 0xb0) onMsg({ kind: 'cc', number: d[1], value: d[2], channel, at: performance.now(), input })
    else if (st === 0x90 && d[2] > 0) onMsg({ kind: 'note', number: d[1], value: d[2], channel, at: performance.now(), input })
  }
  const attach = () => access.inputs.forEach((i) => { i.onmidimessage = handler })
  attach()
  access.onstatechange = () => { attach(); onChange() }
  return {
    inputs: () => Array.from(access.inputs.values()).filter((i) => i.state === 'connected').map((i) => i.name ?? '?'),
    close: () => { access.inputs.forEach((i) => { i.onmidimessage = null }); access.onstatechange = null },
  }
}
