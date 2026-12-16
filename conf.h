// Settings and presets, loaded from json files on the board's flash:
//   /conf.json     settings (data/conf.json in the repo)
//   /presets.json  the built-in sounds (data/presets.json)
//   /saved.json    sounds saved with Record, written by the board; upload_fs.sh keeps it
// Missing files or keys fall back to the defaults below, and the board says so on serial.
#pragma once
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>
#include "params.h"

struct Conf {
  char surface[32] = "/surface.json";
  bool sh1106 = false;       // display driver: "ssd1306" (0.96") or "sh1106" (1.3")
  uint8_t contrast = 40;     // 0..255: lower = less supply current = less noise in the audio
  uint16_t popupMs = 2000;   // how long a control's popup stays up
  uint16_t frameMs = 66;     // display refresh period
  float bendRange = 2;       // pitch bend, semitones each way
  bool tempoSync = true;     // echo / LFO follow the tempo at startup
  uint16_t tapTimeoutMs = 2000;  // a pause this long starts a new tap count
  bool drums = true;         // notes on drumCh play the drum kit (drums.h)
  uint8_t drumCh = 10;       // 1..16, General MIDI: 10
};

static bool readJson(const char *path, JsonDocument &doc) {
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) { Serial.printf("conf: %s: %s\n", path, err.c_str()); return false; }
  return true;
}

static bool writeJson(const char *path, const JsonDocument &doc) {
  File f = LittleFS.open(path, "w");
  if (!f) { Serial.printf("conf: can't write %s\n", path); return false; }
  serializeJson(doc, f);
  f.close();
  return true;
}

static bool mountFs() {
  if (LittleFS.begin(true)) return true;  // formats an empty partition on first use
  Serial.println("conf: flash filesystem failed to mount, running on defaults");
  return false;
}

static void loadConf(Conf &c) {
  JsonDocument doc;
  if (!readJson("/conf.json", doc)) { Serial.println("conf: /conf.json not found, using defaults (run upload_fs.sh)"); return; }
  strlcpy(c.surface, doc["surface"] | c.surface, sizeof c.surface);
  JsonObjectConst d = doc["display"];
  c.sh1106 = !strcmp(d["driver"] | "ssd1306", "sh1106");
  c.contrast = d["contrast"] | c.contrast;
  c.popupMs = d["popup_ms"] | c.popupMs;
  c.frameMs = d["frame_ms"] | c.frameMs;
  c.bendRange = doc["midi"]["bend_range"] | c.bendRange;
  c.tempoSync = doc["tempo"]["sync"] | c.tempoSync;
  c.tapTimeoutMs = doc["tempo"]["tap_timeout_ms"] | c.tapTimeoutMs;
  c.drums = doc["drums"]["enabled"] | c.drums;
  int ch = doc["drums"]["channel"] | (int)c.drumCh;
  if (ch >= 1 && ch <= 16) c.drumCh = ch;
  else Serial.printf("conf: drums.channel %d is not 1..16, using %u\n", ch, c.drumCh);
}

// ---------------------------------------------------------------- presets
static const uint8_t NUM_SLOTS = 16;  // most presets.json can hold; count = how many it has

struct Presets {
  char name[NUM_SLOTS][20];
  Patch factory[NUM_SLOTS];  // from presets.json
  Patch slots[NUM_SLOTS];    // what each slot plays now: saved version or factory
  bool user[NUM_SLOTS];      // slot has a saved version
  uint8_t last = 0;          // slot to load at startup
  uint8_t count = 8;         // slots in presets.json
};

static void patchFromJson(JsonObjectConst o, Patch &p) {
  for (uint8_t i = 0; i < NUM_PARAMS; i++) p.v[i] = constrain(o[PARAMS[i].id] | (int)PARAMS[i].def, 0, 127);
  int a = waveIndex(o["wave_a"] | "saw"), b = waveIndex(o["wave_b"] | "saw");
  p.waveA = a < 0 ? 2 : a;
  p.waveB = b < 0 ? 2 : b;
}

static void patchToJson(const Patch &p, JsonObject o) {
  o["wave_a"] = WAVE_NAMES[p.waveA];
  o["wave_b"] = WAVE_NAMES[p.waveB];
  for (uint8_t i = 0; i < NUM_PARAMS; i++) o[PARAMS[i].id] = p.v[i];
}

static bool storeSaved(const Presets &ps) {
  JsonDocument doc;
  doc["about"] = "Sounds saved with Record on the MiniLab. Slot numbers start at 1. Written by the board.";
  doc["last"] = ps.last + 1;
  JsonObject slots = doc["slots"].to<JsonObject>();
  for (uint8_t i = 0; i < NUM_SLOTS; i++)
    if (ps.user[i]) patchToJson(ps.slots[i], slots[String(i + 1)].to<JsonObject>());
  return writeJson("/saved.json", doc);
}

// Firmware before the json files kept saved sounds in NVS ("misso" / slotN, same Patch layout).
static bool importNvs(Presets &ps) {
  Preferences prefs;
  if (!prefs.begin("misso", false)) return false;
  bool any = false;
  for (uint8_t i = 0; i < NUM_SLOTS; i++) {
    char key[8];
    snprintf(key, sizeof key, "slot%u", i);
    uint8_t raw[LEGACY_PARAMS + 2];  // old layout: 13 params + waveA + waveB
    if (prefs.getBytesLength(key) == sizeof raw && prefs.getBytes(key, raw, sizeof raw) == sizeof raw) {
      Patch &p = ps.slots[i];
      for (uint8_t j = 0; j < NUM_PARAMS; j++) p.v[j] = j < LEGACY_PARAMS ? raw[j] : PARAMS[j].def;
      p.waveA = raw[LEGACY_PARAMS] % NUM_WAVES;
      p.waveB = raw[LEGACY_PARAMS + 1] % NUM_WAVES;
      ps.user[i] = true;
      any = true;
    }
  }
  ps.last = prefs.getUChar("last", 0) % ps.count;
  if (any && storeSaved(ps)) {
    prefs.clear();
    Serial.println("conf: moved your saved sounds from NVS to /saved.json");
  }
  prefs.end();
  return any;
}

static void loadPresets(Presets &ps) {
  JsonDocument doc;
  bool have = readJson("/presets.json", doc);
  if (!have) Serial.println("conf: /presets.json not found, all slots start at the defaults (run upload_fs.sh)");
  JsonArrayConst arr = doc["slots"];
  ps.count = have && arr.size() ? (arr.size() < NUM_SLOTS ? arr.size() : NUM_SLOTS) : 8;
  if (arr.size() > NUM_SLOTS) Serial.printf("conf: presets.json has %u slots, using the first %u\n", arr.size(), NUM_SLOTS);
  for (uint8_t i = 0; i < NUM_SLOTS; i++) {
    JsonObjectConst o = i < arr.size() ? arr[i].as<JsonObjectConst>() : JsonObjectConst();
    char fallback[12];
    snprintf(fallback, sizeof fallback, "Slot %u", i + 1);
    strlcpy(ps.name[i], o["name"] | fallback, sizeof ps.name[i]);
    patchFromJson(o, ps.factory[i]);
    ps.slots[i] = ps.factory[i];
    ps.user[i] = false;
  }

  JsonDocument saved;
  if (readJson("/saved.json", saved)) {
    ps.last = ((saved["last"] | 1) - 1) % ps.count;
    for (JsonPairConst kv : saved["slots"].as<JsonObjectConst>()) {
      int i = atoi(kv.key().c_str()) - 1;
      if (i < 0 || i >= ps.count) continue;  // (a save for a slot that is gone is dropped at the next save)
      patchFromJson(kv.value().as<JsonObjectConst>(), ps.slots[i]);
      ps.user[i] = true;
    }
  } else {
    importNvs(ps);
  }
}
