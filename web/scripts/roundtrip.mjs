// Export of unchanged data must equal the input files (modulo formatting).
// Uses the app's own serializer (src/data/format.ts). Optional args: exported
// files to compare instead, e.g. node scripts/roundtrip.mjs ~/Downloads/surface.json
import { readFileSync } from 'node:fs'
import { fileURLToPath } from 'node:url'
import { basename, dirname, join } from 'node:path'
import { isDeepStrictEqual } from 'node:util'
import { toFileText } from '../src/data/format.ts'

const data = join(dirname(fileURLToPath(import.meta.url)), '../../data')
const keyOrder = (v) => Array.isArray(v) ? v.map(keyOrder) : v && typeof v === 'object'
  ? Object.entries(v).map(([k, x]) => [k, keyOrder(x)]) : v
let bad = 0
const check = (name, orig, text) => {
  const back = JSON.parse(text)
  const same = isDeepStrictEqual(back, orig) && isDeepStrictEqual(keyOrder(back), keyOrder(orig))
  console.log(`${same ? 'OK  ' : 'FAIL'} ${name}: ${text.length} bytes, values and key order ${same ? 'equal' : 'DIFFER'}`)
  if (!same) bad++
}
const files = process.argv.slice(2)
if (files.length) {
  for (const f of files) check(f, JSON.parse(readFileSync(join(data, basename(f)), 'utf8')), readFileSync(f, 'utf8'))
} else {
  for (const n of ['surface.json', 'presets.json']) {
    const orig = JSON.parse(readFileSync(join(data, n), 'utf8'))
    check(n, orig, toFileText(structuredClone(orig)))
  }
}
process.exit(bad ? 1 : 0)
