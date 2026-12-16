// Control surface: which MIDI message does what, loaded from a json file on the
// board's flash (data/surface.json in the repo). The synth only sees actions.
#pragma once
#include <ArduinoJson.h>
#include <LittleFS.h>
#include "params.h"
#include "drums.h"

enum Action : uint8_t {
  A_PARAM,          // arg = ParamId; value 0..127
  A_WAVE_A,         // arg = wave
  A_WAVE_B,
  A_PRESET_BROWSE,  // relative encoder: above 64 = next, below = previous
  A_PRESET_SAVE,    // buttons act on press (value > 0)
  A_PRESET_RELOAD,
  A_PRESET_RESET,
  A_TEMPO_TAP,
  A_TEMPO_SYNC,
  A_NOTES_OFF,
  A_DRUM,           // arg = drum sound (DRUM_SOUNDS); hits on press, velocity = value
};

struct Binding {
  uint8_t action, arg;
  char label[16];  // the control's name, shown on the display
};

static const uint8_t MAX_BINDINGS = 64, UNMAPPED = 255;

struct Surface {
  char name[32] = "none";
  Binding b[MAX_BINDINGS];
  uint8_t n = 0;
  uint8_t cc[128];          // CC number -> binding, any channel
  uint8_t note[128];        // note on padCh -> binding
  uint8_t padCh = 0;        // 1..16; 0 = every channel plays notes
};

static bool parseAction(const char *s, Binding &b) {
  char group[16];
  const char *colon = strchr(s, ':');
  size_t len = colon ? (size_t)(colon - s) : strlen(s);
  if (len >= sizeof group) return false;
  memcpy(group, s, len);
  group[len] = 0;
  const char *arg = colon ? colon + 1 : "";
  b.arg = 0;
  if (!strcmp(group, "param")) {
    int i = paramIndex(arg);
    if (i < 0) return false;
    b.action = A_PARAM; b.arg = i;
  } else if (!strcmp(group, "wave_a") || !strcmp(group, "wave_b")) {
    int w = waveIndex(arg);
    if (w < 0) return false;
    b.action = group[5] == 'a' ? A_WAVE_A : A_WAVE_B; b.arg = w;
  } else if (!strcmp(group, "preset")) {
    if (!strcmp(arg, "browse")) b.action = A_PRESET_BROWSE;
    else if (!strcmp(arg, "save")) b.action = A_PRESET_SAVE;
    else if (!strcmp(arg, "reload")) b.action = A_PRESET_RELOAD;
    else if (!strcmp(arg, "reset")) b.action = A_PRESET_RESET;
    else return false;
  } else if (!strcmp(group, "tempo")) {
    if (!strcmp(arg, "tap")) b.action = A_TEMPO_TAP;
    else if (!strcmp(arg, "sync")) b.action = A_TEMPO_SYNC;
    else return false;
  } else if (!strcmp(group, "drum")) {
    int d = drumIndex(arg);
    if (d < 0) return false;
    b.action = A_DRUM; b.arg = d;
  } else if (!strcmp(group, "notes_off")) {
    b.action = A_NOTES_OFF;
  } else {
    return false;
  }
  return true;
}

// cc / note: one number or a list
static bool bindNumbers(JsonVariantConst v, uint8_t *table, uint8_t idx, const char *label, const char *kind) {
  bool any = false;
  auto one = [&](int n) {
    if (n < 0 || n > 127) { Serial.printf("surface: %s: %s %d out of range\n", label, kind, n); return; }
    if (table[n] != UNMAPPED) Serial.printf("surface: %s: %s %d was already mapped, now it's this\n", label, kind, n);
    table[n] = idx;
    any = true;
  };
  if (v.is<JsonArrayConst>()) for (JsonVariantConst x : v.as<JsonArrayConst>()) one(x.as<int>());
  else if (v.is<int>()) one(v.as<int>());
  return any;
}

static bool loadSurface(Surface &s, const char *path) {
  memset(s.cc, UNMAPPED, sizeof s.cc);
  memset(s.note, UNMAPPED, sizeof s.note);
  s.n = 0;
  File f = LittleFS.open(path, "r");
  if (!f) { Serial.printf("surface: %s not found: no controls mapped (run upload_fs.sh)\n", path); return false; }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) { Serial.printf("surface: %s: %s\n", path, err.c_str()); return false; }

  strlcpy(s.name, doc["name"] | "unnamed", sizeof s.name);
  s.padCh = doc["pad_channel"] | 0;
  for (JsonObjectConst c : doc["controls"].as<JsonArrayConst>()) {
    if (s.n >= MAX_BINDINGS) { Serial.println("surface: too many controls, rest ignored"); break; }
    Binding &b = s.b[s.n];
    strlcpy(b.label, c["label"] | "?", sizeof b.label);
    const char *what = c["do"] | "";
    if (!parseAction(what, b)) { Serial.printf("surface: %s: unknown action \"%s\"\n", b.label, what); continue; }
    bool ccOk = bindNumbers(c["cc"], s.cc, s.n, b.label, "cc");
    bool noteOk = bindNumbers(c["note"], s.note, s.n, b.label, "note");
    if (ccOk || noteOk) s.n++;
    else Serial.printf("surface: %s: no cc or note\n", b.label);
  }
  Serial.printf("surface: %s, %u controls\n", s.name, s.n);
  return true;
}
