// Where surface.json's controls go on the MiniLab 3 drawing: by type, in file
// order (1st..8th knob = page 1 knobs 1-8, 9th..16th = page 2, 1st..4th fader,
// buttons = Record, Play, Stop, Tap, Loop, 8 pads). Anything else is only in the table.
import type { Control } from '../types'

export const SLOTS = { knob: 16, fader: 4, strip: 1, encoder: 1, button: 5, pad: 8 } as const
export const BUTTON_NAMES = ['Record', 'Play', 'Stop', 'Tap', 'Loop']

export type Placement = Record<keyof typeof SLOTS, (number | undefined)[]>

export function place(controls: Control[]): { at: Placement; unplaced: number[] } {
  const at = Object.fromEntries(Object.keys(SLOTS).map((k) => [k, []])) as unknown as Placement
  const unplaced: number[] = []
  controls.forEach((c, i) => {
    const list = (at as Record<string, (number | undefined)[]>)[c.type]
    const max = (SLOTS as Record<string, number>)[c.type]
    if (list && list.length < max) list.push(i)
    else unplaced.push(i)
  })
  for (const k of Object.keys(SLOTS) as (keyof typeof SLOTS)[])
    while (at[k].length < SLOTS[k]) at[k].push(undefined)
  return { at, unplaced }
}

export function slotName(type: string, n: number): string {
  if (type === 'knob') return `Knob ${(n % 8) + 1} · page ${n < 8 ? 1 : 2}`
  if (type === 'button') return BUTTON_NAMES[n] ?? `Button ${n + 1}`
  if (type === 'strip') return 'Mod strip'
  if (type === 'encoder') return 'Encoder'
  return `${type[0].toUpperCase()}${type.slice(1)} ${n + 1}`
}
