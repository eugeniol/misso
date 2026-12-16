// The synth's sound parameters, by name. Surfaces (surface.json) and presets
// (presets.json, saved.json) refer to them by these ids, never by CC number.
#pragma once
#include <Arduino.h>

enum ParamId : uint8_t {
  P_CUTOFF, P_RESONANCE, P_DRIVE, P_DETUNE, P_ECHO_MIX, P_ECHO_TIME, P_FEEDBACK,
  P_LFO_DEPTH, P_VOLUME, P_ATTACK, P_RELEASE, P_LFO_RATE, P_VIBRATO,
  P_DECAY, P_SUSTAIN, P_FILTER_ENV, P_LFO_SHAPE, P_GLIDE, P_OSC_B_TUNE,
  P_CUTOFF_A, P_RESONANCE_A, P_LEVEL_A, P_OSC_A_TUNE, P_CUTOFF_B, P_RESONANCE_B, P_LEVEL_B,
  P_DRUM_LEVEL, P_DRUM_TUNE, P_DRUM_DECAY, P_DRUM_ECHO,
  P_VEL_BRIGHT, P_KEY_TRACK, P_MONO,
  NUM_PARAMS  // keep in step with data/available.json (check_data.py checks)
};

struct ParamInfo {
  const char *id;    // name in the json files
  const char *name;  // shown on the display
  uint8_t def;       // position used when a preset leaves it out
};

static const ParamInfo PARAMS[NUM_PARAMS] = {
    {"cutoff", "Cutoff", 76},       {"resonance", "Resonance", 60}, {"drive", "Drive", 64},
    {"detune", "Detune", 33},       {"echo_mix", "Echo mix", 0},    {"echo_time", "Echo time", 84},
    {"feedback", "Feedback", 59},   {"lfo_depth", "LFO depth", 0},  {"volume", "Volume", 100},
    {"attack", "Attack", 27},       {"release", "Release", 78},     {"lfo_rate", "LFO rate", 72},
    {"vibrato", "Vibrato", 0},      {"decay", "Decay", 57},         {"sustain", "Sustain", 100},
    {"filter_env", "Filter env", 0}, {"lfo_shape", "LFO shape", 0}, {"glide", "Glide", 0},
    {"osc_b_tune", "Osc B tune", 64},
    // each oscillator has its own filter; cutoff and resonance are offsets from the shared ones (64 = same)
    {"cutoff_a", "A cutoff", 64},   {"resonance_a", "A resonance", 64}, {"level_a", "A level", 127},
    {"osc_a_tune", "Osc A tune", 64},
    {"cutoff_b", "B cutoff", 64},   {"resonance_b", "B resonance", 64}, {"level_b", "B level", 127},
    // the drum kit (drums.h): kit-wide, applied from the next hit (level and echo at once)
    {"drum_level", "Drum level", 100}, {"drum_tune", "Drum tune", 64}, {"drum_decay", "Drum decay", 64},
    {"drum_echo", "Drum echo", 0},
    // playing feel, all off by default so older presets sound the same
    {"vel_bright", "Vel bright", 0}, {"key_track", "Key track", 0}, {"mono", "Mono", 0}};

// stepped parameters: 0..127 is split into equal steps
static const uint8_t LFO_SHAPES = 5;
static const char *const LFO_SHAPE_NAMES[LFO_SHAPES] = {"sine", "triangle", "saw", "square", "random"};
static const uint8_t OSC_B_STEPS = 9;  // osc A tune uses the same steps
static const int8_t OSC_B_SEMIS[OSC_B_STEPS] = {-24, -12, -7, -5, 0, 5, 7, 12, 24};
static const uint8_t MONO_MODES = 3;
static const char *const MONO_NAMES[MONO_MODES] = {"poly", "mono", "legato"};
static inline uint8_t stepOf(uint8_t v, uint8_t steps) { return v * steps / 128; }

static const uint8_t NUM_WAVES = 4;
static const char *const WAVE_NAMES[NUM_WAVES] = {"sine", "triangle", "saw", "square"};

// the Patch layout before decay..osc_b_tune existed: only to read old NVS saves
static const uint8_t LEGACY_PARAMS = 13;

// a preset = the position of every parameter (0..127) + the two waveforms
struct Patch {
  uint8_t v[NUM_PARAMS];  // in ParamId order
  uint8_t waveA, waveB;   // index into WAVE_NAMES
};

static int paramIndex(const char *id) {
  for (uint8_t i = 0; i < NUM_PARAMS; i++) if (!strcmp(id, PARAMS[i].id)) return i;
  return -1;
}

static int waveIndex(const char *name) {
  for (uint8_t i = 0; i < NUM_WAVES; i++) if (!strcmp(name, WAVE_NAMES[i])) return i;
  return -1;
}
