// Shapes of misso/data/*.json. Unknown keys are kept as-is (index signatures).

export interface ControlType {
  sends: 'cc' | 'note'
  values: string
  about?: string
}

export interface Display {
  type: string // linear | exp | percent | steps
  from?: number
  to?: number
  unit?: string
  steps?: string[]
  synced_steps?: string[]
  off_at_zero?: boolean
  signed?: boolean
}

export interface Param {
  id: string
  name: string
  group: string
  default: number | string
  about?: string
  kind?: string
  options?: string[]
  display?: Display
  note?: string
}

export interface Action {
  do: string
  name: string
  group?: string
  fits: string[]
  args?: string | string[]
  about?: string
}

export interface Available {
  about?: string
  control_types: Record<string, ControlType>
  groups: { id: string; name: string }[]
  display_types?: Record<string, string>
  params: Param[]
  actions: Action[]
  [k: string]: unknown
}

export type Numbers = number | number[]

export interface Control {
  label: string
  type: string
  cc?: Numbers
  note?: Numbers
  do: string
  [k: string]: unknown
}

export interface Surface {
  name?: string
  about?: string
  pad_channel?: number
  controls: Control[]
  [k: string]: unknown
}

export interface Slot {
  name: string
  [k: string]: unknown
}

export interface Presets {
  about?: string
  slots: Slot[]
  [k: string]: unknown
}

export interface Issue {
  level: 'error' | 'warning'
  msg: string
  control?: number // index in surface.controls
  field?: 'label' | 'type' | 'do' | 'cc' | 'note' | 'controls' | 'pad_channel'
  slot?: number // index in presets.slots
  key?: string // param id / name / wave_a ...
}
