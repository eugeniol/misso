#!/usr/bin/env python3
"""Forward a USB MIDI keyboard (plugged into the Mac) to the ESP32-C3 synth over USB serial,
with a live dashboard of knobs, faders, held keys, waveforms and a preview of the wave shape.

  pip install mido python-rtmidi pyserial rich
  python midi_bridge.py                 # dashboard, first non-IAC MIDI input
  python midi_bridge.py --log           # plain scrolling log instead of the dashboard
  python midi_bridge.py --list          # show MIDI inputs
  python midi_bridge.py --test          # play a test arpeggio
  python midi_bridge.py --view          # dashboard only, nothing sent to the board (= knobs.py)
  python midi_bridge.py --input "Minilab3 MIDI" --port /dev/cu.usbmodem214301
"""
import argparse
import glob
import json
import math
import os
import threading
import time

import mido
import serial

NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
WAVE_NAMES = ["sine", "triangle", "saw", "square"]



def fmt_ms(sec):
    return f"{sec * 1000:.0f} ms" if sec < 1 else f"{sec:.2f} s"


# the same files the board loads (upload_fs.sh puts them there)
DATA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data")


def load_json(name):
    with open(os.path.join(DATA, name)) as f:
        return json.load(f)


def numbers(v):
    return [] if v is None else [v] if isinstance(v, int) else list(v)


# tempo sync, mirrored from the board's state line (bpm=, sync=)
TEMPO = {"bpm": 0.0, "sync": 1}


def synced():
    return TEMPO["sync"] and TEMPO["bpm"] > 0


def fmt_value(d, v):
    """A 0..127 position in real units, from a param's display entry in available.json."""
    if d.get("synced_steps") and synced():
        st = d["synced_steps"]
        return st[v * len(st) // 128]
    t = d["type"]
    if t == "steps":
        return d["steps"][v * len(d["steps"]) // 128]
    if d.get("off_at_zero") and v == 0:
        return "off"
    if t == "percent":
        return f"{d['to'] * v / 127:.0f}%"
    if d.get("signed") and v == 64:
        x = 0  # the middle is exactly "same as the shared setting"
    else:
        x = d["from"] + (d["to"] - d["from"]) * v / 127 if t == "linear" else d["from"] * (d["to"] / d["from"]) ** (v / 127)
    unit = d.get("unit", "")
    if unit == "ms":
        return fmt_ms(x / 1000)
    if x == 0 and d.get("signed"):
        return f"0{'' if unit in ('x', '%') else ' '}{unit}"
    digits = 0 if abs(x) >= 100 else 1 if abs(x) >= 10 else 2
    sign = "+" if d.get("signed") and x > 0.005 else ""
    return f"{sign}{x:.{digits}f}{'' if unit in ('x', '%') else ' '}{unit}"


# parameter id -> (display name, value -> readable text), from available.json
AVAILABLE = load_json("available.json")
PARAMS = {p["id"]: (p["name"], (lambda d: lambda v: fmt_value(d, v))(p["display"]))
          for p in AVAILABLE["params"] if "display" in p}

SURFACE = load_json("surface.json")
PAD_CH = SURFACE.get("pad_channel", 0)  # 1..16, 0 = none
CONTROLS = []    # (label, [cc...], param id): controls that move a parameter
CC_PARAM = {}    # cc -> param id
PAD_WAVE = {}    # pad note -> (0 = osc A / 1 = osc B, wave index)
for c in SURFACE["controls"]:
    group, _, arg = c["do"].partition(":")
    if group == "param" and arg in PARAMS:
        CONTROLS.append((c["label"], numbers(c.get("cc")), arg))
        for n in numbers(c.get("cc")):
            CC_PARAM[n] = arg
    elif group in ("wave_a", "wave_b") and arg in WAVE_NAMES:
        for n in numbers(c.get("note")):
            PAD_WAVE[n] = (0 if group == "wave_a" else 1, WAVE_NAMES.index(arg))
KNOBS = [c for c in CONTROLS if c[0].lower().startswith("knob") and not c[0].endswith("p2")]
KNOBS_P2 = [c for c in CONTROLS if c[0].lower().startswith("knob") and c[0].endswith("p2")]
FADERS = [c for c in CONTROLS if not c[0].lower().startswith("knob")]

# shown until the board reports or a control moves: preset 1
DEFAULTS = {k: v for k, v in load_json("presets.json")["slots"][0].items() if k in PARAMS}
BEND_RANGE = load_json("conf.json").get("midi", {}).get("bend_range", 2)


def note_name(n):
    return f"{NOTE_NAMES[n % 12]}{n // 12 - 1}"


def wave(kind, ph):  # ph in 0..1, returns -1..1
    if kind == 0:
        return math.sin(2 * math.pi * ph)
    if kind == 1:
        return 4 * ph - 1 if ph < 0.5 else 3 - 4 * ph
    if kind == 2:
        return 2 * ph - 1
    return 1.0 if ph < 0.5 else -1.0


def soft_clip(x):  # same curve as the firmware, on a -1..1 scale
    knee = 20000 / 32767
    room = 1 - knee
    a = abs(x)
    if a <= knee:
        return x
    over = a - knee
    return math.copysign(knee + over * room / (over + room), x)


class State:
    def __init__(self):
        self.p = {pid: None for pid in PARAMS}  # None = not moved yet
        self.notes = {}  # held note -> velocity
        self.bend = 0
        self.wave_a = self.wave_b = 2
        self.board = "waiting for board..."
        self.conn = "connecting..."
        self.last_msg = ""
        self.preset = "?"
        self.preset_event = ""
        self.lock = threading.Lock()

    def board_line(self, line):  # lines the synth prints over USB
        with self.lock:
            if line.startswith("alive: "):
                self.board = line[len("alive: "):]
            elif line.startswith("preset: "):
                self.preset_event = line[len("preset: "):]
            elif line.startswith("state: "):
                fields = dict(f.split("=", 1) for f in line[len("state: "):].split(" ") if "=" in f)
                # the name can contain spaces: rebuild it from the raw line
                name = line.split("name=", 1)[1].split(" user=", 1)[0]
                self.preset = f"{fields.get('slot', '?')}  {name}" + (
                    "  (your saved version)" if fields.get("user") == "1" else "  (built-in)")
                self.wave_a = int(fields.get("wa", self.wave_a))
                self.wave_b = int(fields.get("wb", self.wave_b))
                if "bpm" in fields:
                    TEMPO["bpm"] = float(fields["bpm"])
                    TEMPO["sync"] = int(fields.get("sync", 1))
                    src = {"1": "tap", "2": "clock"}.get(fields.get("src"), "held")
                    if TEMPO["bpm"] > 0:
                        self.preset += f"   |   {TEMPO['bpm']:.1f} BPM ({src}, sync {'on' if TEMPO['sync'] else 'off'})"
                for k, v in fields.items():
                    if k in self.p:
                        self.p[k] = int(v)

    def value(self, pid):
        v = self.p[pid]
        return DEFAULTS.get(pid, 0) if v is None else v

    def handle(self, msg):
        with self.lock:
            self.last_msg = str(msg)
            pad = PAD_CH and getattr(msg, "channel", -1) == PAD_CH - 1
            if msg.type == "control_change":
                pid = CC_PARAM.get(msg.control)
                if pid:
                    self.p[pid] = msg.value
            elif msg.type == "note_on" and pad:  # pads: waveforms, per surface.json
                if msg.velocity and msg.note in PAD_WAVE:
                    osc, w = PAD_WAVE[msg.note]
                    if osc == 0:
                        self.wave_a = w
                    else:
                        self.wave_b = w
            elif msg.type == "note_on" and msg.velocity:
                self.notes[msg.note] = msg.velocity
            elif msg.type in ("note_off", "note_on") and not pad:
                self.notes.pop(msg.note, None)
            elif msg.type == "pitchwheel":
                self.bend = msg.pitch


def render(st):
    from rich.console import Group
    from rich.panel import Panel
    from rich.table import Table
    from rich.text import Text

    with st.lock:
        def control_table(title, rows):
            t = Table(title=title, expand=True, title_justify="left", pad_edge=False)
            t.add_column("control", no_wrap=True)
            t.add_column("CC", justify="right", style="dim")
            t.add_column("position", ratio=1)
            t.add_column("value", justify="right", no_wrap=True)
            for label, ccs, pid in rows:
                name, fmt = PARAMS[pid]
                v = st.value(pid)
                moved = st.p[pid] is not None
                filled = round(v / 127 * 16)
                bar = "█" * filled + "·" * (16 - filled)
                t.add_row(f"{label:<10} {name}", "/".join(map(str, ccs)),
                          Text(f"{bar} {v:3d}", style="cyan" if moved else "dim"),
                          Text(fmt(v), style="bold" if moved else "dim"))
            return t

        # held keys
        keys = Text()
        if st.notes:
            for n, vel in sorted(st.notes.items()):
                keys.append(f" {note_name(n)} ", style="black on green")
                keys.append(f"{vel:3d}  ", style="dim")
        else:
            keys.append("(no keys held)", style="dim")
        bend = st.bend / 8192 * BEND_RANGE
        keys.append(f"\npitch bend {bend:+.2f} semitones", style="dim" if abs(bend) < 0.01 else "yellow")

        # wave preview: osc A + osc B through the drive stage (before filter and echo)
        drive = 2 ** (st.value("drive") / 25)
        cols, rows = 64, 9
        grid = [[" "] * cols for _ in range(rows)]
        mid = rows // 2
        for i in range(cols):
            ph = i / cols
            s = soft_clip((wave(st.wave_a, ph) + wave(st.wave_b, ph)) / 2 * 0.5 * drive)
            grid[round((1 - s) / 2 * (rows - 1))][i] = "•"
            if grid[mid][i] == " ":
                grid[mid][i] = "─"
        preview = Text("\n".join("".join(r) for r in grid), style="magenta")
        wave_title = (f"wave  A: {WAVE_NAMES[st.wave_a]}  +  B: {WAVE_NAMES[st.wave_b]}   "
                      f"drive {drive:.1f}x")

        preset = Text()
        preset.append(f"preset {st.preset}", style="bold green")
        if st.preset_event:
            preset.append(f"     last: {st.preset_event}", style="dim")
        preset.append("\nencoder = browse   Record = save   Play = reload   Stop = reset to built-in",
                      style="dim")
        return Group(
            Panel(preset, title=f"Preset   ·   surface: {SURFACE.get('name', '?')}", title_align="left"),
            control_table("Knobs  ·  page 1 (Arturia mode)", KNOBS),
            *([control_table("Knobs  ·  page 2 (DAW mode)", KNOBS_P2)] if KNOBS_P2 else []),
            control_table("Faders & strips", FADERS),
            Panel(keys, title="Keys", title_align="left"),
            Panel(preview, title=wave_title, title_align="left"),
            Text(f"{st.conn}   |   {st.board}", style="dim"),
            Text(f"last MIDI: {st.last_msg}", style="dim"),
            Text("dim = synth default, not moved yet   ·   Ctrl-C to quit", style="dim italic"),
        )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--input", help="substring of the MIDI input name")
    ap.add_argument("--port", help="serial port of the ESP32-C3")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--log", action="store_true", help="scrolling log instead of the dashboard")
    ap.add_argument("--test", action="store_true", help="play a test arpeggio, no keyboard needed")
    ap.add_argument("--view", action="store_true",
                    help="only show the dashboard; never open the board's serial port")
    args = ap.parse_args()

    def find_port():
        return args.port or (sorted(glob.glob("/dev/cu.usbmodem*")) or [None])[0]

    if args.test:
        ser = serial.Serial(find_port(), 115200)
        for n in (60, 64, 67, 72, 67, 64, 60):
            ser.write(bytes([0x90, n, 100])); time.sleep(0.25)
            ser.write(bytes([0x80, n, 0])); time.sleep(0.05)
        ser.write(bytes([0x90, 48, 100, 0x90, 55, 100, 0x90, 64, 100])); time.sleep(1.5)
        ser.write(bytes([0xB0, 123, 0])); time.sleep(0.5)
        return

    inputs = mido.get_input_names()
    if args.list or not inputs:
        print("MIDI inputs:", *inputs or ["(none)"], sep="\n  ")
        return
    real = [n for n in inputs if "IAC" not in n] or inputs  # skip macOS virtual bus
    name = next((n for n in inputs if args.input and args.input.lower() in n.lower()), real[0])

    st = State()
    conn = {"ser": None}
    log = print if args.log else (lambda *a: None)

    def connect():  # (re)open the board's serial port, waiting for it to come back
        while True:
            port = find_port()
            if port:
                try:
                    conn["ser"] = serial.Serial(port, 115200, timeout=0.2)
                    st.conn = (f"{name}  (view only: reading status from {port}, not forwarding)"
                               if args.view else f"{name} -> board on {port}")
                    log("  bridge: connected to", port)
                    return
                except (serial.SerialException, OSError):
                    pass
            time.sleep(0.5)

    def echo():  # read what the board reports; reconnect if it vanishes
        while True:
            ser = conn["ser"]
            try:
                line = ser.readline().decode(errors="replace").strip()
                if line:
                    log("  board:", line)
                    st.board_line(line)
            except (serial.SerialException, OSError, AttributeError):
                if conn["ser"] is ser:
                    st.conn = "board disconnected, waiting..."
                    log("  bridge: board disconnected, waiting for it...")
                    conn["ser"] = None
                    try:
                        ser.close()
                    except Exception:
                        pass
                    connect()
                else:
                    time.sleep(0.2)

    if args.view:
        st.board = "waiting for board status..."

        def watch():  # read-only: show what the synth reports, send nothing
            connect()
            echo()
        threading.Thread(target=watch, daemon=True).start()
    else:
        connect()
        threading.Thread(target=echo, daemon=True).start()

    def forward(msg):
        if msg.type in ("clock", "active_sensing", "sysex"):
            return
        st.handle(msg)
        log("keys :", msg)
        ser = conn["ser"]
        if ser is not None and not args.view:
            try:
                ser.write(bytes(msg.bytes()))
            except (serial.SerialException, OSError):
                pass  # the echo thread notices and reconnects

    midi_in = mido.open_input(name, callback=forward)
    try:
        if args.log:
            print(f"{name}  ->  {'(view only)' if args.view else 'board'}   (Ctrl-C to stop)")
            while True:
                time.sleep(1)
        else:
            from rich.live import Live
            with Live(render(st), refresh_per_second=20, screen=True) as live:
                while True:
                    time.sleep(0.05)
                    live.update(render(st))
    except KeyboardInterrupt:
        pass
    finally:
        midi_in.close()
        if conn["ser"] and not args.view:
            try:
                conn["ser"].write(bytes([0xB0, 123, 0]))  # all notes off
            except (serial.SerialException, OSError):
                pass


if __name__ == "__main__":
    main()
