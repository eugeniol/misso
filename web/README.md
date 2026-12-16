# misso web setup

A single-page app for setting up misso: what each MiniLab 3 control does
(`data/surface.json`) and the presets (`data/presets.json`). The list of
everything you can assign comes from `data/available.json`. The app imports
all three files from `../data` when it is built, so a new build always matches
the repo.

## Run

```sh
cd misso/web
npm install
npm run dev          # http://localhost:5173, reloads when you edit src/ or ../data/*.json
```

## Build

```sh
npm run build        # type-checks, then writes dist/index.html
npm run preview      # serves dist/ to check the build
npm run roundtrip    # exporting unchanged data gives back the same JSON as data/*.json
```

The output is one self-contained file, **`dist/index.html`** (about 70 KB,
24 KB gzipped). The JS and CSS are inlined, and nothing is loaded from the
network, so the ESP32 can serve it from flash over its own access point. You
can also just open the file in a browser.

The app is React code that runs on Preact's compat layer
(`vite.config.ts` aliases `react`/`react-dom` to `preact/compat`). This keeps
the build about 4x smaller.

## Using it

- **Controls**: a drawing of the MiniLab 3. Click a control to choose its
  action, its label (up to 15 characters, shown on the OLED) and its CC or note
  numbers. *Page 1 / Page 2* switches the knobs between Arturia mode and DAW
  mode. Controls are placed on the drawing by type, in file order: the first 8
  knobs are page 1, the next 8 are page 2, then 4 faders, 1 strip, 1 encoder,
  the buttons in the order Record/Play/Stop/Tap/Loop, and 8 pads. Any other
  controls appear as chips under the drawing and in the Table.
- **Table**: every control in surface.json, editable inline. You can add,
  remove and reorder controls, and set `name` and `pad_channel`.
- **Presets**: 1 to 16 slots (the MiniLab encoder steps through as many as
  there are); *Duplicate slot* and *Remove slot* change the count. Each slot has a name (up to 19 characters), waves, and
  a slider for each param, grouped as in available.json. Each slider shows its
  real value (ms, kHz, steps, off). *Preview as tempo-synced* shows the
  `synced_steps` instead.
- **MIDI learn** (Chrome/Edge, https or localhost, needs your permission):
  click *Connect MIDI*, then *Learn* on a control and move it on the MiniLab.
  *Learn + add* adds the number to the control's list. The control you move
  also lights up and is selected. Without Web MIDI, you type the numbers in.
- **Checks**: the same rules as `check_data.py` run while you edit. These
  include duplicate CC/note numbers, an action that fits the control type,
  labels of 15 characters or fewer, 64 controls or fewer, and values in
  0..127. Problems are marked on the control, and the header button lists
  them. If there are errors, Export asks before saving.
- **Open…** loads a surface.json or presets.json from disk. The app tells
  them apart by shape. **Export** downloads the file with the same keys in the
  same order, including keys it doesn't know (such as `about`). It keeps one
  control or slot per line.

## Code

- `src/data/store.ts`: the data layer. Components only use the `DataStore`
  interface (`loadSurface`, `loadPresets`, `saveSurface`, `savePresets`).
  `BundledStore` (the default) uses the built-in files and downloads on save.
  `HttpStore` uses `GET`/`PUT /surface.json` and `/presets.json` on the board.
  It is chosen with `?api` or `?api=http://192.168.4.1`. The board does not
  serve this API yet, so this code is untested.
- `src/data/format.ts`: writes the JSON files in the repo's style.
- `src/model.ts`: the action catalog from available.json, the validation
  (mirrors check_data.py, minus the firmware checks) and the value display.
- `src/midi.ts`: Web MIDI.
- `src/components/`: the drawing, control panel, table and presets view.
