// JSON text in the style of the repo's files: top-level keys one per line,
// arrays of objects one object per line, compact objects with ", " / ": ".
// Key order is whatever the object has (we never reorder keys).

export function compact(v: unknown): string {
  if (Array.isArray(v)) return '[' + v.map(compact).join(', ') + ']'
  if (v && typeof v === 'object')
    return '{' + Object.entries(v as Record<string, unknown>)
      .filter(([, x]) => x !== undefined)
      .map(([k, x]) => JSON.stringify(k) + ': ' + compact(x)).join(', ') + '}'
  return JSON.stringify(v)
}

export function toFileText(obj: Record<string, unknown>): string {
  const lines = Object.entries(obj)
    .filter(([, v]) => v !== undefined)
    .map(([k, v]) => {
      let val: string
      if (Array.isArray(v) && v.length && v.every((e) => e && typeof e === 'object' && !Array.isArray(e)))
        val = '[\n' + v.map((e) => '    ' + compact(e)).join(',\n') + '\n  ]'
      else if (v && typeof v === 'object' && !Array.isArray(v))
        val = '{\n' + Object.entries(v as Record<string, unknown>)
          .map(([k2, x]) => '    ' + JSON.stringify(k2) + ': ' + compact(x)).join(',\n') + '\n  }'
      else val = compact(v)
      return '  ' + JSON.stringify(k) + ': ' + val
    })
  return '{\n' + lines.join(',\n') + '\n}\n'
}
