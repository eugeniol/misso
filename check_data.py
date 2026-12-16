#!/usr/bin/env python3
"""Check misso's data files against each other and against the firmware.

    python3 check_data.py            # exits 1 if anything is wrong

Checks: available.json lists exactly the params in params.h (same ids, defaults
and order of stepped choices); every control in surface.json has a known type,
a valid action that fits its type, and numbers no other control uses; every
preset value is a known param in 0..127; the drum sounds and their General MIDI
notes (drums.h) match available.json's drum:<sound> action and "drums" list;
conf.json's drum channel is 1..16.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
errors, warnings = [], []


def load(name):
    with open(os.path.join(HERE, "data", name)) as f:
        return json.load(f)


def numbers(v):
    return [] if v is None else [v] if isinstance(v, int) else list(v)


avail = load("available.json")
surface = load("surface.json")
presets = load("presets.json")
conf = load("conf.json")

# --- available.json vs params.h
src = open(os.path.join(HERE, "params.h")).read()
fw = re.findall(r'\{"(\w+)",\s*"[^"]*",\s*(\d+)\}', src.split("PARAMS[NUM_PARAMS]")[1].split("};")[0])
fw = {pid: int(d) for pid, d in fw}
num_params = len(re.findall(r"\bP_\w+", src.split("enum ParamId")[1].split("NUM_PARAMS")[0]))
if len(fw) != num_params:
    errors.append(f"params.h: {num_params} ParamIds but {len(fw)} PARAMS entries")
params = {p["id"]: p for p in avail["params"]}
movable = {pid for pid, p in params.items() if p.get("kind") != "choice"}
for pid in fw.keys() - movable:
    errors.append(f"available.json: param '{pid}' is in the firmware but not listed")
for pid in movable - fw.keys():
    errors.append(f"available.json: param '{pid}' is listed but the firmware has no such param")
for pid in fw.keys() & movable:
    if params[pid]["default"] != fw[pid]:
        errors.append(f"available.json: '{pid}' default {params[pid]['default']}, firmware says {fw[pid]}")

def c_list(name):  # string array from params.h
    m = re.search(name + r"\[\w+\]\s*=\s*\{([^}]*)\}", src)
    return re.findall(r'"([^"]*)"', m.group(1)) if m else None

if c_list("LFO_SHAPE_NAMES") != params["lfo_shape"]["display"]["steps"]:
    errors.append("available.json: lfo_shape steps differ from LFO_SHAPE_NAMES in params.h")
if c_list("MONO_NAMES") != params["mono"]["display"]["steps"]:
    errors.append("available.json: mono steps differ from MONO_NAMES in params.h")
m = re.search(r"OSC_B_SEMIS\[\w+\]\s*=\s*\{([^}]*)\}", src)
if m and len(m.group(1).split(",")) != len(params["osc_b_tune"]["display"]["steps"]):
    errors.append("available.json: osc_b_tune has a different number of steps than OSC_B_SEMIS")
waves = c_list("WAVE_NAMES")
groups = {g["id"] for g in avail["groups"]}
for p in avail["params"]:
    if p.get("group") not in groups:
        errors.append(f"available.json: param '{p['id']}' has unknown group '{p.get('group')}'")

# --- actions
types = avail["control_types"]
fits = {}  # action -> control types it fits
for a in avail["actions"]:
    group, _, arg = a["do"].partition(":")
    if arg == "<param>":
        for pid in movable:
            fits[f"param:{pid}"] = a["fits"]
    elif arg.startswith("<"):
        for x in a["args"]:
            fits[f"{group}:{x}"] = a["fits"]
    else:
        fits[a["do"]] = a["fits"]
for g in ("wave_a", "wave_b"):
    for w in waves:
        if f"{g}:{w}" not in fits:
            errors.append(f"available.json: action {g}:{w} missing")

# --- drums: drums.h vs available.json
dsrc = open(os.path.join(HERE, "drums.h")).read()
rows = re.findall(r'\{"(\w+)",\s*(\d+),\s*(\d+),', dsrc.split("DRUM_SOUNDS[] = {")[1].split("};")[0])
drum_names = [n for n, _, _ in rows]
if len(set(drum_names)) != len(drum_names):
    errors.append("drums.h: a drum sound name is used twice")
fw_notes = {}
for n, a, b in rows:
    for note in (int(a), int(b)):
        if not note:
            continue
        if note in fw_notes:
            errors.append(f"drums.h: note {note} is on both {fw_notes[note]} and {n}")
        fw_notes[note] = n
drum_action = next((a for a in avail["actions"] if a["do"] == "drum:<sound>"), None)
if not drum_action:
    errors.append("available.json: no drum:<sound> action")
elif drum_action["args"] != drum_names:
    errors.append("available.json: drum:<sound> args differ from the sounds in drums.h (same names, same order)")
av_notes = {}
for d in avail.get("drums", {}).get("notes", []):
    if d["sound"] not in drum_names:
        errors.append(f"available.json: drums note {d['note']}: unknown sound '{d['sound']}'")
    if d["note"] in av_notes:
        errors.append(f"available.json: drums note {d['note']} is listed twice")
    av_notes[d["note"]] = d["sound"]
if av_notes != fw_notes:
    diff = sorted(set(av_notes.items()) ^ set(fw_notes.items()))
    errors.append(f"available.json: drums notes differ from drums.h: {diff}")

# --- conf.json
dconf = conf.get("drums", {})
drum_ch = dconf.get("channel", 10)
if not (isinstance(drum_ch, int) and 1 <= drum_ch <= 16):
    errors.append(f"conf.json: drums.channel {drum_ch} must be 1..16")
if not isinstance(dconf.get("enabled", True), bool):
    errors.append("conf.json: drums.enabled must be true or false")

# --- surface.json
seen_cc, seen_note = {}, {}
for c in surface["controls"]:
    lab = c.get("label", "?")
    if len(lab) > 15:
        errors.append(f"surface.json: label '{lab}' is longer than 15 characters (the display cuts it)")
    t = c.get("type")
    if t not in types:
        errors.append(f"surface.json: {lab}: type '{t}' is not one of {', '.join(types)}")
    do = c.get("do")
    if do not in fits:
        errors.append(f"surface.json: {lab}: '{do}' is not an action in available.json")
    elif t in types and t not in fits[do]:
        warnings.append(f"surface.json: {lab}: '{do}' is meant for {'/'.join(fits[do])}, not a {t}")
    want = types.get(t, {}).get("sends")
    if want == "cc" and "cc" not in c or want == "note" and "note" not in c:
        errors.append(f"surface.json: {lab}: a {t} needs '{want}'")
    for key, seen in (("cc", seen_cc), ("note", seen_note)):
        for n in numbers(c.get(key)):
            if not 0 <= n <= 127:
                errors.append(f"surface.json: {lab}: {key} {n} is outside 0..127")
            elif n in seen:
                errors.append(f"surface.json: {key} {n} is used by both {seen[n]} and {lab}")
            else:
                seen[n] = lab
if len(surface["controls"]) > 64:
    errors.append(f"surface.json: {len(surface['controls'])} controls, the firmware holds 64")

# --- presets.json
if not 1 <= len(presets["slots"]) <= 16:
    errors.append(f"presets.json: {len(presets['slots'])} slots, the board holds 1..16")
for i, s in enumerate(presets["slots"], 1):
    for k, v in s.items():
        if k == "name":
            continue
        if k in ("wave_a", "wave_b"):
            if v not in waves:
                errors.append(f"presets.json: slot {i}: {k} '{v}' is not a wave")
        elif k not in fw:
            errors.append(f"presets.json: slot {i}: unknown param '{k}'")
        elif not (isinstance(v, int) and 0 <= v <= 127):
            errors.append(f"presets.json: slot {i}: {k} = {v}, must be 0..127")
    for k in fw.keys() - s.keys():
        warnings.append(f"presets.json: slot {i}: no '{k}', uses the default {fw[k]}")

# pads on the drum channel: a bound note does its action, so that drum is not heard from it
infos = []
if dconf.get("enabled", True) and surface.get("pad_channel") == drum_ch:
    shadow = sorted(n for n in seen_note if n in fw_notes)
    if shadow:
        infos.append("drum channel = pad channel: notes " + ", ".join(f"{n} ({fw_notes[n]})" for n in shadow)
                     + " do their pad action instead of the drum")

for i in infos:
    print("info:", i)
for w in warnings:
    print("warning:", w)
for e in errors:
    print("error:", e)
print(f"{len(fw)} params, {len(surface['controls'])} controls, {len(presets['slots'])} presets: "
      + ("OK" if not errors else f"{len(errors)} errors"))
sys.exit(1 if errors else 0)
