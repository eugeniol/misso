// misso: 4-voice polyphonic MIDI synth for ESP32-C3 using Mozzi 2.
//
// MIDI in (both active at the same time):
//   - 5-pin DIN / TRS MIDI via an optocoupler -> GPIO 20 (UART1 RX, 31250 baud)
//   - raw MIDI bytes over USB serial (see midi_bridge.py, for USB keyboards)
// Audio out, picked at compile time with AUDIO_I2S (default 1):
//   1 = PCM5102A I2S DAC: BCK GPIO5, LCK GPIO6, DIN GPIO7, SCK to GND; 16 bit, same sound on L and R
//   0 = PWM on GPIO 4 -> RC low-pass -> amp (the original path). Build it with
//       arduino-cli compile --build-property "compiler.cpp.extra_flags=-DAUDIO_I2S=0" ...
// Display: 128x64 I2C OLED (SSD1306 or SH1106) on SDA GPIO0 / SCL GPIO1, powered from 3V3.
//   Shows the control you move (name, value, bar) for 2 s, then a status screen.
//
// Signal chain: 2 detuned saws per voice -> ADSR -> drive -> resonant low-pass
//               (LFO wobble) -> echo -> master volume -> + drums -> soft clipper
//
// Drums (drums.h): an 808-style kit, synthesized, 4 voices. Notes on the drum channel
//   (conf.json "drums", General MIDI channel 10) play it with the GM note map (kick 36,
//   snare 38, hats 42/44/46...; the list is in available.json "drums"). A note there that
//   surface.json binds to a pad action does that action instead. Any pad or button can also
//   hit one sound (drum:<sound>). drum_level / drum_tune / drum_decay / drum_echo are params.
//   Drums skip the synth's filters and chord normalization; drum_echo sends them into the echo.
//
// Everything you might want to change without touching code lives in data/ and is
// uploaded to the board's flash with upload_fs.sh:
//   data/surface.json  the controller: which knob / fader / pad / button sends what, and what
//                      it does. Ships with the Arturia MiniLab 3, Arturia and DAW modes.
//   data/conf.json     display, pitch bend and tempo settings
//   data/presets.json  the built-in sounds (up to 16)
//   saved.json         sounds you save with Record; written by the board, kept by upload_fs.sh
//
// Presets: the encoder browses the slots, Record saves, Play reloads, Stop resets to built-in;
//   a program change also selects a slot.
// Tempo: MIDI clock, or Tap. With a tempo, echo time and LFO rate pick note lengths;
//   Loop toggles that sync.

#ifndef AUDIO_I2S
#define AUDIO_I2S 1
#endif

#if AUDIO_I2S
// Mozzi's own I2S mode uses a driver the current ESP32 core removed, so Mozzi hands
// samples to audioOutput() below and we send them with the new i2s_std driver.
#define MOZZI_AUDIO_MODE MOZZI_OUTPUT_EXTERNAL_CUSTOM
#define MOZZI_AUDIO_BITS 16
#else
#define MOZZI_AUDIO_MODE MOZZI_OUTPUT_PWM
#define MOZZI_AUDIO_PIN_1 4
#endif
#define MOZZI_CONTROL_RATE 256

#include <Mozzi.h>
#if AUDIO_I2S
#include "i2s_out.h"
#endif
#include <Oscil.h>
#include <ADSR.h>
#include <ResonantFilter.h>
#include <mozzi_midi.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <tables/saw2048_int8.h>
#include <tables/sin2048_int8.h>
#include <tables/triangle2048_int8.h>
#include <tables/square_no_alias_2048_int8.h>
#include "params.h"
#include "surface.h"
#include "conf.h"
#include "drums.h"
static_assert(MOZZI_AUDIO_RATE == DRUM_RATE, "drums.h assumes the audio rate");

// waveforms selectable from the pads (all tables are 2048 cells)
static const int8_t *const WAVES[4] = {SIN2048_DATA, TRIANGLE2048_DATA, SAW2048_DATA,
                                       SQUARE_NO_ALIAS_2048_DATA};
static uint8_t waveA = 2, waveB = 2;  // saw + saw

static Conf conf;        // conf.json
static Surface surface;  // surface.json

static const int MIDI_RX_PIN = 20;
static const int MIDI_TX_PIN = 21;  // unused, UART needs one
static const uint8_t NUM_VOICES = 4;
static const int LED_PIN = 8;  // onboard LED on most C3 boards (active low)

// ---------------------------------------------------------------- voices
struct Voice {
  Oscil<SAW2048_NUM_CELLS, MOZZI_AUDIO_RATE> a{SAW2048_DATA};
  Oscil<SAW2048_NUM_CELLS, MOZZI_AUDIO_RATE> b{SAW2048_DATA};
  ADSR<MOZZI_CONTROL_RATE, MOZZI_AUDIO_RATE> env;
  uint8_t note = 0;
  float pitch = 0;  // what it sounds now, in notes: glides toward note
  uint8_t velocity = 0;
  bool held = false;
  uint32_t age = 0;
};

static Voice voices[NUM_VOICES];
static LowPassFilter16 lpfA, lpfB;  // one per oscillator
static uint32_t noteCounter = 0;

// ---------------------------------------------------------------- parameters
static float bendSemis = 0;
static float vibSemis = 0;          // current vibrato offset, from the LFO
static float vibDepth = 0;          // CC1 mod strip: 0..0.5 semitones
static float detuneRatio = 1.006f;  // knob 4: osc B pitch ratio
static float coarseRatio = 1.0f;    // osc_b_tune: osc B octave / fifth / fourth
static float coarseRatioA = 1.0f;   // osc_a_tune
static int32_t cutOffs[2] = {0, 0}, resOffs[2] = {0, 0};  // per-oscillator filter offsets (cutoff_a/b, resonance_a/b)
static int32_t levelA = 127, levelB = 127;                 // level_a/b, 127 = as loud as before the split
static uint16_t resA = 30000, resB = 30000;                // resonance + offset, read by the audio loop
static float glideK = 1.0f;         // share of the way to the target note per control tick (1 = no glide)
static float glideFrom = -1;        // pitch of the last note played, where the next one glides from
static float fenv = 0;              // filter envelope, 1 at each new note, decays to 0
static float fenvK = 0.98f;         // its decay per control tick, follows the decay time
static int32_t fenvAmt = 0;         // filter_env, 0..127
static int32_t velBright = 0;       // vel_bright, 0..127: velocity opens the filter
static int32_t keyTrack = 0;        // key_track, 0..127: filter follows the note (127 = 1 octave/octave)
static uint8_t lastNote = 48, lastVel = 100;  // the newest note, for vel_bright and key_track
static uint8_t monoMode = 0;        // 0 poly, 1 mono (retrigger), 2 legato
static uint8_t noteStack[8];        // mono: keys held, newest last
static uint8_t stackN = 0;
static uint8_t lfoShape = 0;        // index into LFO_SHAPE_NAMES
static int32_t lfoHold = 0, lfoPrev = 0;  // random shape: value held for one LFO cycle
static uint16_t cutoff = 40000;     // knob 1
static uint16_t resonance = 30000;  // knob 2
static int32_t drive = 94;          // knob 3, Q4 (16 = 1x), default ~6x
static int32_t masterVol = 100;     // fader 1, 0..127 (127 = unity)
static int32_t lfoDepth = 0;        // knob 8, 0..127
static int32_t echoMix = 0;         // knob 5, Q8 (256 = wet as loud as dry)
static int32_t echoFb = 110;        // knob 7, Q8
static int32_t echoTarget = 9830;   // knob 6, delay in samples (~300 ms)
static int32_t drumGain = 100;      // drum_level, 0..127 (127 = unity)
static int32_t drumSend = 0;        // drum_echo, 0..127

// per-voice-count gain so chords are not louder than single notes (Q8, ~1/sqrt(n))
static const int32_t NORM[NUM_VOICES + 1] = {256, 256, 181, 148, 128};
static int32_t normTarget = 256;
static int32_t normGainQ16 = 256 << 16;

// LFO (control rate) for filter wobble and vibrato
static Oscil<SIN2048_NUM_CELLS, MOZZI_CONTROL_RATE> lfo(SIN2048_DATA);

// echo: 1 s of 16-bit audio in RAM
static const uint32_t ECHO_LEN = 32768;  // power of two, = 1 s at 32768 Hz
static int16_t echoBuf[ECHO_LEN];
static uint32_t echoW = 0;
static int32_t echoLenQ8 = 9830 << 8;  // glides toward echoTarget (tape-like)
static int32_t echoTone = 0;           // one-pole low-pass state in the feedback

// tempo (see the tempo section)
static float bpm = 0;            // 0 = no tempo yet
static uint8_t tempoSrc = 0;     // 0 none / held, 1 tap, 2 clock
static bool tempoSync = true;   // set from conf.json at startup

// diagnostics
static int32_t peak = 0;
static uint32_t lastReport = 0;
static uint32_t cpuCycles = 0, cpuSamples = 0;

// display events, written by the synth, read by the display task
enum { EV_NONE, EV_PARAM, EV_WAVE, EV_PRESET, EV_TEMPO };
static volatile uint8_t evKind = EV_NONE, evIdx = 0, evVal = 0, evSrc = UNMAPPED;  // evSrc: binding that caused it
static volatile uint32_t evMs = 0;
static volatile int32_t uiPeak = 0;      // output level since the display last looked
static volatile uint32_t uiLoad = 0;     // audio CPU %, updated every 2 s
static volatile uint32_t lastMidiMs = 0;
static bool loadingPatch = false;        // true while a preset is applied: no per-knob popups
static uint8_t curSrc = UNMAPPED;        // binding being handled right now, for the popup label
static void uiEvent(uint8_t kind, uint8_t idx, uint8_t val) {
  evIdx = idx; evVal = val; evSrc = curSrc; evMs = millis(); evKind = kind;
}

// ---------------------------------------------------------------- helpers
static float expMap(uint8_t val, float lo, float hi) {  // 0..127 -> lo..hi, exponential
  return lo * powf(hi / lo, val / 127.0f);
}

static inline int32_t softClip(int32_t x) {  // linear below KNEE, then bends toward full scale
  const int32_t KNEE = 20000, ROOM = 32767 - KNEE;
  int32_t a = x < 0 ? -x : x;
  if (a <= KNEE) return x;
  int32_t over = a - KNEE;
  int32_t y = KNEE + (int32_t)((int64_t)over * ROOM / (over + ROOM));
  return x < 0 ? -y : y;
}

static void retune(Voice &v) {
  float f = mtof(v.pitch + bendSemis + vibSemis);
  v.a.setFreq(f * coarseRatioA);
  v.b.setFreq(f * detuneRatio * coarseRatio);
}

// ---------------------------------------------------------------- MIDI handlers
static void setWave(uint8_t osc, uint8_t w) {
  if (osc == 0) waveA = w; else waveB = w;
  for (auto &v : voices) (osc == 0 ? v.a : v.b).setTable(WAVES[w]);
  if (!loadingPatch) uiEvent(EV_WAVE, osc, w);
  Serial.printf("wave: A=%s B=%s\n", WAVE_NAMES[waveA], WAVE_NAMES[waveB]);
}

static void stackRemove(uint8_t note) {
  uint8_t k = 0;
  for (uint8_t i = 0; i < stackN; i++) if (noteStack[i] != note) noteStack[k++] = noteStack[i];
  stackN = k;
}

// mono / legato: everything plays on voice 0
static void monoNoteOn(uint8_t note, uint8_t vel) {
  Voice &v = voices[0];
  bool slur = monoMode == 2 && v.held && stackN > 0;  // legato: a key is still down
  stackRemove(note);
  if (stackN == sizeof noteStack) stackRemove(noteStack[0]);
  noteStack[stackN++] = note;
  lastNote = note;
  if (!slur) { lastVel = vel; fenv = velBright ? 1.0f - velBright * (127 - vel) / (127.0f * 127.0f) : 1.0f; }
  if (glideK >= 1) v.pitch = note;  // else it glides from where it is
  v.note = note;
  glideFrom = note;
  if (!slur) v.velocity = vel;
  v.held = true;
  v.age = ++noteCounter;
  retune(v);
  if (!slur) v.env.noteOn();
}

static void monoNoteOff(uint8_t note) {
  stackRemove(note);
  Voice &v = voices[0];
  if (!v.held || v.note != note) return;  // not the one sounding
  if (stackN) {                             // back to the newest key still down, without a new attack
    v.note = lastNote = noteStack[stackN - 1];
    if (glideK >= 1) v.pitch = v.note;
    glideFrom = v.note;
    retune(v);
  } else {
    v.held = false;
    v.env.noteOff();
  }
}

static void noteOn(uint8_t note, uint8_t vel) {
  if (monoMode) { monoNoteOn(note, vel); return; }
  // reuse a voice already playing this note, else a free one, else the oldest
  Voice *pick = nullptr;
  for (auto &v : voices) if (v.note == note && v.env.playing()) { pick = &v; break; }
  if (!pick) for (auto &v : voices) if (!v.env.playing()) { pick = &v; break; }
  if (!pick) {
    pick = &voices[0];
    for (auto &v : voices) if (v.age < pick->age) pick = &v;
  }
  pick->note = note;
  pick->pitch = glideK < 1 && glideFrom >= 0 ? glideFrom : note;
  glideFrom = note;
  lastNote = note;
  lastVel = vel;
  fenv = velBright ? 1.0f - velBright * (127 - vel) / (127.0f * 127.0f) : 1.0f;  // soft notes open it less
  // one filter envelope for all voices (there is one filter): every new note restarts it
  pick->velocity = vel;
  pick->held = true;
  pick->age = ++noteCounter;
  retune(*pick);
  pick->env.noteOn();  // attack from current level: no click on reuse
}

static void noteOff(uint8_t note) {
  if (monoMode) { monoNoteOff(note); return; }
  for (auto &v : voices)
    if (v.held && v.note == note) { v.held = false; v.env.noteOff(); }
}

// ---------------------------------------------------------------- presets
// slots (as many as presets.json has, up to 16): built-in sounds from presets.json, your saved versions in saved.json (see conf.h)
static Presets presets;
static uint8_t slot = 0;
static uint8_t cur[NUM_PARAMS];  // current parameter positions

static void setParam(uint8_t i, uint8_t val);
static void setWave(uint8_t osc, uint8_t w);

// Printing is slow (software float formatting, ~3 ms for a full report), so the synth only
// asks for it; reportTask() prints from a low-priority task while the audio waits on the DAC.
static volatile bool wantState = false;
static void printState() { wantState = true; }

static void printStateNow() {  // machine-readable, parsed by midi_bridge.py
  Serial.printf("state: slot=%u name=%s user=%u wa=%u wb=%u", slot + 1, presets.name[slot],
                presets.user[slot], waveA, waveB);
  for (uint8_t i = 0; i < NUM_PARAMS; i++) Serial.printf(" %s=%u", PARAMS[i].id, cur[i]);
  Serial.printf(" bpm=%.1f sync=%u src=%u\n", bpm, tempoSync, tempoSrc);
}

static void applyPatch(const Patch &p) {
  loadingPatch = true;
  for (uint8_t i = 0; i < NUM_PARAMS; i++) setParam(i, p.v[i]);
  setWave(0, p.waveA);
  setWave(1, p.waveB);
  loadingPatch = false;
}

static void selectSlot(uint8_t s, const char *what) {
  slot = s % presets.count;
  applyPatch(presets.slots[slot]);
  uiEvent(EV_PRESET, slot, strstr(what, "reset") ? 3 : strstr(what, "reloaded") ? 2 : 0);
  Serial.printf("preset: %u %s %s%s\n", slot + 1, presets.name[slot], what,
                presets.user[slot] ? " (your saved version)" : "");
  printState();
}

static void saveSlot() {
  Patch &p = presets.slots[slot];
  memcpy(p.v, cur, NUM_PARAMS);
  p.waveA = waveA;
  p.waveB = waveB;
  presets.user[slot] = true;
  presets.last = slot;
  bool ok = storeSaved(presets);
  Serial.printf("preset: %u %s saved%s\n", slot + 1, presets.name[slot], ok ? "" : " (only until power-off: flash write failed)");
  uiEvent(EV_PRESET, slot, 1);
  printState();
}

static void resetSlot() {
  presets.slots[slot] = presets.factory[slot];
  presets.user[slot] = false;
  storeSaved(presets);
  selectSlot(slot, "reset to built-in");
}


// ---------------------------------------------------------------- tempo
// From MIDI clock (24 ticks per beat) or a tap button (tempo:tap in surface.json).
// While a tempo is known and sync is on, echo time and LFO rate pick note lengths.
// tempo:sync switches that on and off.
static uint32_t beatOriginMs = 0;
static uint32_t tapMs[5];
static uint8_t tapN = 0;
static uint32_t clkUs[49];
static uint8_t clkN = 0, clkHead = 0;
static uint32_t clkTicks = 0, lastClkUs = 0;
static volatile bool clkSeen = false;

static const uint8_t ECHO_DIVS = 10, LFO_DIVS = 8;
static const float ECHO_BEATS[ECHO_DIVS] = {0.125f, 0.25f, 1 / 3.0f, 0.375f, 0.5f, 2 / 3.0f, 0.75f, 1, 1.5f, 2};
static const char *const ECHO_DIV[ECHO_DIVS] = {"1/32", "1/16", "1/8 trip", "1/16 dot", "1/8",
                                                "1/4 trip", "1/8 dot", "1/4", "1/4 dot", "1/2"};
static const float LFO_BEATS[LFO_DIVS] = {8, 4, 2, 1, 0.5f, 1 / 3.0f, 0.25f, 0.125f};  // beats per cycle
static const char *const LFO_DIV[LFO_DIVS] = {"2 bars", "1 bar", "1/2", "1/4", "1/8", "1/8 trip", "1/16", "1/32"};

static inline bool synced() { return tempoSync && bpm > 0; }

static void applyEcho(uint8_t v) {
  float sec;
  if (synced()) {
    sec = ECHO_BEATS[v * ECHO_DIVS / 128] * 60.0f / bpm;
    while (sec > 0.99f) sec *= 0.5f;  // the echo buffer holds 1 s
  } else {
    sec = expMap(v, 0.03f, 0.99f);
  }
  echoTarget = (int32_t)(sec * MOZZI_AUDIO_RATE);
}

static void applyLfoRate(uint8_t v) {
  lfo.setFreq(synced() ? bpm / 60.0f / LFO_BEATS[v * LFO_DIVS / 128] : expMap(v, 0.1f, 20.0f));
}

static void setTempo(float b, uint8_t src) {
  if (b < 30) b = 30; else if (b > 300) b = 300;
  bool changed = fabsf(b - bpm) > 0.05f;
  bpm = b;
  tempoSrc = src;
  if (changed) { applyEcho(cur[P_ECHO_TIME]); applyLfoRate(cur[P_LFO_RATE]); }
}

static float beatPhase() {  // 0..1 within the current beat
  if (bpm <= 0) return 0;
  return fmodf((millis() - beatOriginMs) * bpm / 60000.0f, 1.0f);
}

static void onTap() {
  uint32_t now = millis();
  if (tapN && now - tapMs[tapN - 1] > conf.tapTimeoutMs) tapN = 0;  // a pause starts a new count
  if (tapN == 5) { memmove(tapMs, tapMs + 1, 4 * sizeof tapMs[0]); tapN = 4; }
  tapMs[tapN++] = now;
  if (tapN >= 2 && tempoSrc != 2) setTempo(60000.0f * (tapN - 1) / (now - tapMs[0]), 1);
  if (tempoSrc != 2) beatOriginMs = now;
  Serial.printf("tempo: %.1f bpm (tap %u)\n", bpm, tapN);
}

static void onClock() {  // 0xF8; timestamps have control-rate resolution, so average over 2 beats
  uint32_t now = micros();
  if (now - lastClkUs > 1000000) { clkN = 0; clkTicks = 0; }
  lastClkUs = now;
  clkUs[clkHead] = now;
  clkHead = (clkHead + 1) % 49;
  if (clkN < 49) clkN++;
  if (clkTicks++ % 24 == 0) beatOriginMs = millis();
  if (clkN == 49) {
    float b = 60e6f * 48 / 24 / (now - clkUs[clkHead]);
    setTempo(tempoSrc == 2 ? bpm + (b - bpm) * 0.25f : b, 2);
  }
  clkSeen = true;
}

// one parameter, 0..127 -> the sound
static void setParam(uint8_t i, uint8_t val) {
  if (i >= NUM_PARAMS) return;
  cur[i] = val;
  if (!loadingPatch) uiEvent(EV_PARAM, i, val);
  switch (i) {
    case P_CUTOFF: cutoff = 2000 + (uint16_t)val * 500; break;
    case P_RESONANCE: resonance = (uint16_t)val * 500; break;
    case P_DRIVE: drive = (int32_t)(16.0f * powf(2.0f, val / 25.0f)); break;   // 1x..34x
    case P_DETUNE:                                                            // 0..40 cents
      detuneRatio = powf(2.0f, (val * 40.0f / 127.0f) / 1200.0f);
      for (auto &v : voices) if (v.env.playing()) retune(v);
      break;
    case P_ECHO_MIX: echoMix = val * 2; break;                                // 0..254
    case P_ECHO_TIME: applyEcho(val); break;
    case P_FEEDBACK: echoFb = val * 236 / 127; break;                         // 0..~92%
    case P_LFO_DEPTH: lfoDepth = val; break;
    case P_VOLUME: masterVol = val; break;
    case P_ATTACK: for (auto &v : voices) v.env.setAttackTime((unsigned int)expMap(val, 1, 2000)); break;
    case P_RELEASE: for (auto &v : voices) v.env.setReleaseTime((unsigned int)expMap(val, 10, 4000)); break;
    case P_LFO_RATE: applyLfoRate(val); break;
    case P_VIBRATO: vibDepth = val * (0.5f / 127.0f); break;
    case P_DECAY: {
      float ms = expMap(val, 10, 4000);
      for (auto &v : voices) v.env.setDecayTime((unsigned int)ms);
      fenvK = expf(-1000.0f / (MOZZI_CONTROL_RATE * ms));  // filter env falls to 37% in the decay time
      break;
    }
    case P_SUSTAIN: {
      uint8_t lvl = val * 255 / 127;
      for (auto &v : voices) { v.env.setDecayLevel(lvl); v.env.setSustainLevel(lvl); }
      break;
    }
    case P_FILTER_ENV: fenvAmt = val; break;
    case P_LFO_SHAPE:
      lfoShape = stepOf(val, LFO_SHAPES);
      lfo.setTable(WAVES[lfoShape < NUM_WAVES ? lfoShape : 2]);  // random reads the saw to find each cycle
      break;
    case P_GLIDE:  // 0 = off, else 10 ms..2 s to get most of the way there
      glideK = val ? 1.0f - expf(-1000.0f / (MOZZI_CONTROL_RATE * expMap(val, 10, 2000))) : 1.0f;
      break;
    case P_OSC_B_TUNE:
    case P_OSC_A_TUNE:
      (i == P_OSC_A_TUNE ? coarseRatioA : coarseRatio) = powf(2.0f, OSC_B_SEMIS[stepOf(val, OSC_B_STEPS)] / 12.0f);
      for (auto &v : voices) if (v.env.playing()) retune(v);
      break;
    case P_CUTOFF_A: cutOffs[0] = ((int32_t)val - 64) * 500; break;      // +-32000, = +-8 kHz
    case P_CUTOFF_B: cutOffs[1] = ((int32_t)val - 64) * 500; break;
    case P_RESONANCE_A: resOffs[0] = ((int32_t)val - 64) * 1000; break;  // +-the whole range
    case P_RESONANCE_B: resOffs[1] = ((int32_t)val - 64) * 1000; break;
    case P_LEVEL_A: levelA = val; break;
    case P_LEVEL_B: levelB = val; break;
    case P_DRUM_LEVEL: drumGain = val; break;
    case P_DRUM_TUNE: drumTune = powf(2.0f, ((int)val - 64) / 64.0f); break;    // +-1 octave
    case P_DRUM_DECAY: drumDecay = powf(2.0f, ((int)val - 64) / 32.0f); break;  // 0.25x..3.9x
    case P_DRUM_ECHO: drumSend = val; break;
    case P_VEL_BRIGHT: velBright = val; break;
    case P_KEY_TRACK: keyTrack = val; break;
    case P_MONO: {
      uint8_t m = stepOf(val, MONO_MODES);
      if ((m != 0) != (monoMode != 0)) {  // poly <-> mono: start clean
        for (auto &v : voices) { v.held = false; v.env.noteOff(); }
        stackN = 0;
      }
      monoMode = m;
      break;
    }
  }
}

static void allNotesOff() {
  for (auto &v : voices) { v.held = false; v.env.noteOff(); }
  stackN = 0;
  drumsSilence();
}

// a surface binding fired (see surface.json); val is the CC value or note velocity
static void doBinding(uint8_t idx, uint8_t val) {
  if (idx >= surface.n) return;
  const Binding &b = surface.b[idx];
  curSrc = idx;
  switch (b.action) {
    case A_PARAM: setParam(b.arg, val); break;
    case A_WAVE_A: if (val) setWave(0, b.arg); break;
    case A_WAVE_B: if (val) setWave(1, b.arg); break;
    case A_PRESET_BROWSE:
      if (val > 64) selectSlot(slot + 1, "loaded");
      else if (val < 64) selectSlot(slot + presets.count - 1, "loaded");
      break;
    case A_PRESET_SAVE: if (val) saveSlot(); break;
    case A_PRESET_RELOAD: if (val) selectSlot(slot, "reloaded"); break;
    case A_PRESET_RESET: if (val) resetSlot(); break;
    case A_TEMPO_TAP: if (val) { onTap(); uiEvent(EV_TEMPO, 0, 0); } break;
    case A_TEMPO_SYNC:
      if (val) {
        tempoSync = !tempoSync;
        applyEcho(cur[P_ECHO_TIME]);
        applyLfoRate(cur[P_LFO_RATE]);
        uiEvent(EV_TEMPO, 1, tempoSync);
      }
      break;
    case A_NOTES_OFF: if (val) allNotesOff(); break;
    case A_DRUM: if (val) drumHit(b.arg, val); break;  // no popup: drums would flood the display
  }
  curSrc = UNMAPPED;
}

static void controlChange(uint8_t cc, uint8_t val) {
  if (cc == 120 || cc == 123) { allNotesOff(); return; }  // MIDI standard: all sound / notes off
  if (cc < 128 && surface.cc[cc] != UNMAPPED) doBinding(surface.cc[cc], val);
}

// Minimal MIDI byte parser with running status; one instance per input.
struct MidiParser {
  uint8_t status = 0, data[2], count = 0;

  bool onPadChannel() const { return surface.padCh && (status & 0x0F) == surface.padCh - 1; }
  bool onDrumChannel() const { return conf.drums && (status & 0x0F) == conf.drumCh - 1; }

  void feed(uint8_t b) {
    if (b >= 0xF8) {                         // realtime
      if (b == 0xF8) onClock();
      else if (b == 0xFA) { clkTicks = 0; }  // start: next tick is beat 1
      return;
    }
    if (b & 0x80) { status = (b < 0xF0) ? b : 0; count = 0; return; }
    if (!status) return;
    data[count++] = b;
    uint8_t type = status & 0xF0;
    uint8_t need = (type == 0xC0 || type == 0xD0) ? 1 : 2;
    if (count < need) return;
    count = 0;
    switch (type) {
      case 0x90:
        // pads: their action from surface.json; else on the drum channel a drum; never a synth note
        if (onPadChannel() && surface.note[data[0]] != UNMAPPED) { doBinding(surface.note[data[0]], data[1]); break; }
        if (onDrumChannel()) {  // one-shots: note-off is ignored, unmapped GM notes are silent
          int d = drumForNote(data[0]);
          if (d >= 0 && data[1]) drumHit(d, data[1]);
          break;
        }
        if (onPadChannel()) break;
        if (data[1]) noteOn(data[0], data[1]); else noteOff(data[0]);
        break;
      case 0x80: if (!onPadChannel() && !onDrumChannel()) noteOff(data[0]); break;
      case 0xB0: controlChange(data[0], data[1]); break;
      case 0xC0: selectSlot(data[0], "loaded"); break;  // program change
      case 0xE0: {
        int bend = ((int)data[1] << 7 | data[0]) - 8192;
        bendSemis = bend * (conf.bendRange / 8192.0f);
        for (auto &v : voices) if (v.env.playing()) retune(v);
        break;
      }
    }
  }
};

static MidiParser dinParser, usbParser;
static uint32_t dinBytes = 0;
static uint8_t dinLast[24], dinLastN = 0;  // raw bytes since the last report
static volatile uint32_t rxEdges = 0;      // falling edges on the MIDI RX pin
static void IRAM_ATTR onRxEdge() { rxEdges++; }

// ---------------------------------------------------------------- display
// Runs in its own FreeRTOS task: an I2C frame takes ~25 ms, far longer than one
// control tick, and the I2C driver sleeps while the bytes go out, so audio keeps running.
// Driver, contrast and timing come from conf.json ("display").
static const int OLED_SDA = 0, OLED_SCL = 1;
static U8G2 *oledDev = nullptr;  // SSD1306 or SH1106, picked at startup
#define oled (*oledDev)
static const char *const NOTE_NAMES[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const PRESET_ACT[4] = {"loaded", "saved", "reloaded", "reset"};

static void fmtTime(char *b, size_t n, float s) {
  if (s < 1.0f) snprintf(b, n, "%d ms", (int)(s * 1000 + 0.5f));
  else snprintf(b, n, "%.2f s", s);
}

static void fmtParam(uint8_t i, uint8_t v, char *b, size_t n) {  // same units as the dashboard
  switch (i) {
    case P_CUTOFF: snprintf(b, n, "%.1f kHz", (2000 + v * 500) / 65536.0f * 16.384f); break;
    case P_DRIVE: snprintf(b, n, "%.1fx", powf(2.0f, v / 25.0f)); break;
    case P_DETUNE: snprintf(b, n, "%d cents", (v * 40 + 63) / 127); break;
    case P_ECHO_MIX: snprintf(b, n, "%d%%", v * 2 * 100 / 256); break;
    case P_ECHO_TIME:
      if (synced()) snprintf(b, n, "%s", ECHO_DIV[v * ECHO_DIVS / 128]);
      else fmtTime(b, n, expMap(v, 0.03f, 0.99f));
      break;
    case P_FEEDBACK: snprintf(b, n, "%d%%", v * 236 * 100 / 127 / 256); break;
    case P_ATTACK: fmtTime(b, n, expMap(v, 1, 2000) / 1000.0f); break;
    case P_RELEASE: fmtTime(b, n, expMap(v, 10, 4000) / 1000.0f); break;
    case P_LFO_RATE:
      if (synced()) snprintf(b, n, "%s", LFO_DIV[v * LFO_DIVS / 128]);
      else snprintf(b, n, "%.2f Hz", expMap(v, 0.1f, 20.0f));
      break;
    case P_VIBRATO: snprintf(b, n, "+-%.2f semi", v * 0.5f / 127); break;
    case P_DECAY: fmtTime(b, n, expMap(v, 10, 4000) / 1000.0f); break;
    case P_LFO_SHAPE: snprintf(b, n, "%s", LFO_SHAPE_NAMES[stepOf(v, LFO_SHAPES)]); break;
    case P_MONO: snprintf(b, n, "%s", MONO_NAMES[stepOf(v, MONO_MODES)]); break;
    case P_GLIDE:
      if (v) fmtTime(b, n, expMap(v, 10, 2000) / 1000.0f); else snprintf(b, n, "off");
      break;
    case P_DRUM_TUNE: snprintf(b, n, v == 64 ? "0 semi" : "%+.1f semi", (v - 64) * 12 / 64.0f); break;
    case P_DRUM_DECAY: snprintf(b, n, "%.2fx", powf(2.0f, (v - 64) / 32.0f)); break;
    case P_CUTOFF_A: case P_CUTOFF_B: snprintf(b, n, "%+.1f kHz", (v - 64) * 0.125f); break;
    case P_RESONANCE_A: case P_RESONANCE_B: snprintf(b, n, "%+d%%", (int)lroundf((v - 64) * 100 / 63.5f)); break;
    case P_OSC_A_TUNE:
    case P_OSC_B_TUNE: {
      int8_t st = OSC_B_SEMIS[stepOf(v, OSC_B_STEPS)];
      snprintf(b, n, st ? "%+d semi" : "unison", st);
      break;
    }
    default: snprintf(b, n, "%d%%", (v * 100 + 63) / 127); break;  // resonance, LFO depth, volume, sustain, filter env, drum level / echo
  }
}

static void drawWave(uint8_t w, int x0, int y0, int wd, int ht) {  // one cycle, for the wave popup
  int py = 0;
  for (int x = 0; x < wd; x++) {
    float ph = (float)x / wd, y;
    switch (w) {
      case 0: y = sinf(ph * 6.2832f); break;
      case 1: y = ph < 0.25f ? ph * 4 : ph < 0.75f ? 2 - ph * 4 : ph * 4 - 4; break;
      case 2: y = 1 - 2 * ph; break;
      default: y = ph < 0.5f ? 1 : -1; break;
    }
    int yy = y0 + ht / 2 - (int)(y * (ht / 2 - 1));
    if (x) oled.drawLine(x0 + x - 1, py, x0 + x, yy); else oled.drawPixel(x0, yy);
    py = yy;
  }
}

static void drawCentered(const char *s, int y) {
  oled.drawStr((128 - oled.getStrWidth(s)) / 2, y, s);
}

static void drawPopup(uint8_t kind, uint8_t idx, uint8_t val, uint8_t src) {
  char buf[24];
  oled.setFont(u8g2_font_6x12_tr);
  if (kind == EV_PARAM) {
    if (src < surface.n) oled.drawStr(0, 10, surface.b[src].label);
    oled.setFont(u8g2_font_helvB12_tr);
    oled.drawStr(0, 28, PARAMS[idx].name);
    fmtParam(idx, val, buf, sizeof buf);
    oled.setFont(u8g2_font_helvB18_tr);
    oled.drawStr(0, 52, buf);
    oled.drawFrame(0, 57, 128, 7);
    oled.drawBox(1, 58, val * 126 / 127, 5);
  } else if (kind == EV_WAVE) {
    oled.drawStr(0, 10, idx == 0 ? "Oscillator A" : "Oscillator B");
    oled.setFont(u8g2_font_helvB18_tr);
    oled.drawStr(0, 36, WAVE_NAMES[val]);
    drawWave(val, 8, 42, 112, 20);
  } else if (kind == EV_TEMPO) {
    oled.drawStr(0, 10, idx == 0 ? "Tap tempo" : "Beat sync");
    oled.setFont(u8g2_font_helvB18_tr);
    if (idx == 1) oled.drawStr(0, 40, val ? "on" : "off");
    else if (bpm > 0) { snprintf(buf, sizeof buf, "%.1f", bpm); oled.drawStr(0, 40, buf); }
    else oled.drawStr(0, 40, "tap again");
    oled.setFont(u8g2_font_6x12_tr);
    if (idx == 0 && bpm > 0) oled.drawStr(0, 58, tempoSrc == 2 ? "BPM (clock wins)" : "BPM");
    if (idx == 1) oled.drawStr(0, 58, val ? "echo + LFO follow the beat" : "echo in ms, LFO in Hz");
  } else {
    snprintf(buf, sizeof buf, "Preset %u", idx + 1);
    oled.drawStr(0, 10, buf);
    oled.setFont(u8g2_font_helvB12_tr);
    oled.drawStr(0, 32, presets.name[idx]);
    oled.setFont(u8g2_font_helvB10_tr);
    oled.drawStr(0, 54, PRESET_ACT[val]);
    if (presets.user[idx] && val != 3) { oled.setFont(u8g2_font_6x12_tr); oled.drawStr(70, 54, "your ver."); }
  }
}

static void drawStatus(int32_t level) {
  char buf[32];
  // preset bar (inverted)
  oled.drawBox(0, 0, 128, 15);
  oled.setDrawColor(0);
  oled.setFont(u8g2_font_helvB10_tr);
  snprintf(buf, sizeof buf, "%u %s%s", slot + 1, presets.name[slot], presets.user[slot] ? "*" : "");
  oled.drawStr(3, 12, buf);
  if (millis() - lastMidiMs < 150) oled.drawDisc(121, 7, 3);  // MIDI activity
  oled.setDrawColor(1);

  oled.setFont(u8g2_font_6x12_tr);
  snprintf(buf, sizeof buf, "A %s  B %s", WAVE_NAMES[waveA], WAVE_NAMES[waveB]);
  oled.drawStr(0, 27, buf);

  // voices: a box per voice, filled while it sounds, then the held notes
  int x = 0;
  for (auto &v : voices) {
    if (v.env.playing()) oled.drawBox(x, 32, 9, 9); else oled.drawFrame(x, 32, 9, 9);
    x += 12;
  }
  buf[0] = 0;
  for (auto &v : voices)
    if (v.held && strlen(buf) < 20) {
      char n[6];
      snprintf(n, sizeof n, "%s%d ", NOTE_NAMES[v.note % 12], v.note / 12 - 1);
      strcat(buf, n);
    }
  oled.drawStr(52, 41, buf);

  // output level, then tempo with a beat light (or audio CPU when there is no tempo)
  oled.drawFrame(0, 50, 62, 9);
  oled.drawBox(1, 51, level * 60 / 32767, 7);
  oled.drawVLine(1 + 20000 * 60 / 32767, 49, 11);  // soft-clip knee
  if (bpm > 0) {
    snprintf(buf, sizeof buf, "%.0f BPM%s", bpm, tempoSync ? "" : " free");
    oled.drawStr(68, 58, buf);
    if (beatPhase() < 0.15f) oled.drawDisc(123, 54, 3); else oled.drawCircle(123, 54, 3);
  } else {
    snprintf(buf, sizeof buf, "CPU %lu%%", (unsigned long)uiLoad);
    oled.drawStr(68, 58, buf);
  }
}

static void oledTask(void *) {
  Wire.begin(OLED_SDA, OLED_SCL, 400000);
  uint8_t addr = 0;
  for (uint8_t a : {0x3C, 0x3D}) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { addr = a; break; }
  }
  if (!addr) {
    Serial.println("oled: no display found at 0x3C/0x3D (check SDA GPIO0, SCL GPIO1, 3V3, GND)");
    vTaskDelete(nullptr);
  }
  if (conf.sh1106) oledDev = new U8G2_SH1106_128X64_NONAME_F_HW_I2C(U8G2_R0, U8X8_PIN_NONE, OLED_SCL, OLED_SDA);
  else oledDev = new U8G2_SSD1306_128X64_NONAME_F_HW_I2C(U8G2_R0, U8X8_PIN_NONE, OLED_SCL, OLED_SDA);
  oled.setI2CAddress(addr << 1);
  oled.setBusClock(400000);
  oled.begin();
  oled.setContrast(conf.contrast);
  Serial.printf("oled: %s found at 0x%02X\n", conf.sh1106 ? "SH1106" : "SSD1306", addr);
  int32_t level = 0;
  static uint8_t shown[1024];  // last frame sent: only talk on I2C when the picture changes
  for (;;) {
    int32_t p = uiPeak;
    uiPeak = 0;
    level = p > level ? p : level * 3 / 4;  // fast attack, slow fall
    uint8_t kind = evKind, idx = evIdx, val = evVal, src = evSrc;
    oled.clearBuffer();
    if (kind != EV_NONE && millis() - evMs < conf.popupMs) drawPopup(kind, idx, val, src);
    else drawStatus(level);
    if (memcmp(oled.getBufferPtr(), shown, sizeof shown)) {
      oled.sendBuffer();
      memcpy(shown, oled.getBufferPtr(), sizeof shown);
    }
    vTaskDelay(pdMS_TO_TICKS(conf.frameMs));
  }
}

static void startDisplay() {
  // same priority as the Arduino loop (1): FreeRTOS time-slices the two
  xTaskCreate(oledTask, "oled", 4096, nullptr, 0, nullptr);  // lowest: runs only while the audio waits on the DAC
}

// ---------------------------------------------------------------- Mozzi
void setup() {
  Serial.setTxBufferSize(4096);  // status lines go out in the background: a blocking print would stall the audio
  Serial.setTxTimeoutMs(0);       // and with no computer listening, drop them instead of waiting
  Serial.begin(115200);      // USB CDC: MIDI bytes from midi_bridge.py
  Serial.setTxTimeoutMs(0);  // never block audio if nobody is reading
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  Serial1.begin(31250, SERIAL_8N1, MIDI_RX_PIN, MIDI_TX_PIN);
  attachInterrupt(MIDI_RX_PIN, onRxEdge, FALLING);

  for (auto &v : voices) {
    v.env.setADLevels(255, 200);
    v.env.setTimes(5, 150, 60000, 400);  // attack, decay, sustain (max), release ms
  }
  lfo.setFreq(2.0f);
  if (mountFs()) {
    loadConf(conf);
    loadSurface(surface, conf.surface);
  }
  tempoSync = conf.tempoSync;
  loadPresets(presets);  // defaults if the files are missing
  slot = presets.last;
  selectSlot(slot, "loaded at startup");
  lpfA.setCutoffFreqAndResonance(cutoff, resonance);
  lpfB.setCutoffFreqAndResonance(cutoff, resonance);
  startDisplay();
#if AUDIO_I2S
  Serial.println(startI2s() ? "audio: I2S DAC on BCK 5, LCK 6, DIN 7" : "audio: I2S start FAILED");
#else
  Serial.println("audio: PWM on GPIO4");
#endif
  printStateNow();
  xTaskCreate(reportTask, "report", 4096, nullptr, 0, nullptr);
  startMozzi();
#if AUDIO_I2S
  // Arduino's loop() sleeps 5 ms every 2 s on single-core chips (a click with a short DAC
  // buffer), so the synth runs in its own task. It sleeps only while waiting on the DAC.
  xTaskCreate([](void *) { for (;;) audioHook(); }, "audio", 8192, nullptr, 5, nullptr);
#endif
}

static uint32_t ctrlMaxUs = 0;
static struct Report {
  int32_t peak; uint32_t load, rate, dinBytes, rxEdges, ctrlMaxUs, underruns = 0, slowestUs = 0;
  uint8_t voices, rxPin, raw[24], rawN;
} report;
static volatile bool wantReport = false;

static void reportTask(void *) {
  for (;;) {
    if (wantReport) {
      wantReport = false;
      const Report &r = report;
      Serial.printf("alive: peak %ld/32767, audio cpu %lu%%, rate %lu Hz, voices %u, din bytes %lu, rx pin %d edges %lu",
                    (long)r.peak, (unsigned long)r.load, (unsigned long)r.rate, r.voices,
                    (unsigned long)r.dinBytes, r.rxPin, (unsigned long)r.rxEdges);
#if AUDIO_I2S
      Serial.printf(", underruns %lu, slowest block %lu us, control max %lu us", (unsigned long)r.underruns,
                    (unsigned long)r.slowestUs, (unsigned long)r.ctrlMaxUs);
#endif
      Serial.println();
      if (r.rawN) {
        Serial.print("din raw:");
        for (uint8_t i = 0; i < r.rawN; i++) Serial.printf(" %02X", r.raw[i]);
        Serial.println();
      }
    }
    if (wantState) { wantState = false; printStateNow(); }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
static void updateControlBody();
void updateControl() {
  uint32_t t0 = micros();
  updateControlBody();
  uint32_t d = micros() - t0;
  if (d > ctrlMaxUs) ctrlMaxUs = d;
}

static void updateControlBody() {
  while (Serial1.available()) {
    uint8_t b = Serial1.read();
    dinBytes++;
    if (dinLastN < sizeof(dinLast)) dinLast[dinLastN++] = b;
    dinParser.feed(b);
    lastMidiMs = millis();
  }
  while (Serial.available()) { usbParser.feed(Serial.read()); lastMidiMs = millis(); }

  if (tempoSrc == 2 && micros() - lastClkUs > 1500000) tempoSrc = 0;  // clock stopped: hold the last tempo

  // LFO: filter wobble (lfo_depth) and vibrato (mod strip)
  int32_t l = lfo.next();  // -128..127
  if (lfoShape == 4) {     // random: a new value each time the saw wraps
    if (l < lfoPrev - 64) lfoHold = (int32_t)(esp_random() & 0xFF) - 128;
    lfoPrev = l;
    l = lfoHold;
  }
  int32_t c = cutoff + (int32_t)(fenv * fenvAmt * 400);  // filter env: up to ~+50000
  if (velBright) c += ((int32_t)lastVel - 80) * velBright * 2;  // +-~3 kHz around a medium hit
  if (keyTrack) {  // octave per octave at 127, around C3
    c = (int32_t)(c * exp2f(((int32_t)lastNote - 48) * keyTrack / (12.0f * 127.0f)));
  }
  c += (l * lfoDepth * 240) >> 7;  // LFO: up to ~+-30000
  fenv *= fenvK;
  for (uint8_t o = 0; o < 2; o++) {  // each oscillator's filter: the shared settings + its offsets
    int32_t co = c + cutOffs[o], r = (int32_t)resonance + resOffs[o];
    if (co < 800) co = 800; else if (co > 65535) co = 65535;
    if (r < 0) r = 0; else if (r > 63500) r = 63500;
    (o ? lpfB : lpfA).setCutoffFreqAndResonance((uint16_t)co, (uint16_t)r);
    (o ? resB : resA) = (uint16_t)r;
  }
  float vib = vibDepth * l / 128.0f;
  bool vibChanged = vib != vibSemis;
  vibSemis = vib;

  uint8_t active = 0;
  for (auto &v : voices) {
    v.env.update();
    if (!v.env.playing()) continue;
    active++;
    bool gliding = v.pitch != v.note;
    if (gliding) {
      v.pitch += (v.note - v.pitch) * glideK;
      if (fabsf(v.note - v.pitch) < 0.01f) v.pitch = v.note;
    }
    if (vibChanged || gliding) retune(v);
  }
  normTarget = NORM[active];
  drumsUpdate();  // frees drum voices that have died away
  digitalWrite(LED_PIN, active ? LOW : HIGH);

  if (millis() - lastReport > 2000) {
    uint32_t rate = cpuSamples * 1000ULL / (millis() - lastReport);  // samples made per second: should be MOZZI_AUDIO_RATE
    lastReport = millis();
    uint32_t budget = getCpuFrequencyMhz() * 1000000UL / MOZZI_AUDIO_RATE;
    uint32_t load = cpuSamples ? (cpuCycles / cpuSamples) * 100 / budget : 0;
    uiLoad = load;
    Report &r = report;  // snapshot; reportTask prints it
    r.peak = peak; r.load = load; r.rate = rate; r.voices = active; r.dinBytes = dinBytes;
    r.rxPin = digitalRead(MIDI_RX_PIN); r.rxEdges = rxEdges; r.ctrlMaxUs = ctrlMaxUs;
#if AUDIO_I2S
    r.underruns = i2sUnderruns; r.slowestUs = i2sMaxGenUs;
    i2sMaxGenUs = 0;
#endif
    memcpy(r.raw, dinLast, dinLastN); r.rawN = dinLastN;
    dinLastN = 0; ctrlMaxUs = 0;
    wantReport = true;
    wantState = true;
    peak = 0; cpuCycles = 0; cpuSamples = 0;
  }
}

AudioOutput updateAudio() {
  uint32_t t0 = ESP.getCycleCount();

  int32_t mixA = 0, mixB = 0;
  for (auto &v : voices) {
    int32_t gain = ((int32_t)v.env.next() * v.velocity) >> 7;  // 8 bit
    mixA += (int32_t)v.a.next() * gain;                        // 16 bit per voice
    mixB += (int32_t)v.b.next() * gain;
  }
  // chord-level compensation, glided per sample so it never clicks
  normGainQ16 += ((normTarget << 16) - normGainQ16) >> 9;
  int32_t g = normGainQ16 >> 8;
  int32_t sA = (int32_t)(((int64_t)mixA * g * levelA) >> 25);  // ~15 bit each, A + B at full level = the old sum
  int32_t sB = (int32_t)(((int64_t)mixB * g * levelB) >> 25);

  // per oscillator: drive, then its filter (input pulled down as its resonance rises)
  sA = softClip((sA * drive) >> 4);
  sB = softClip((sB * drive) >> 4);
  sA = (int32_t)(((int64_t)sA * (98304 - resA)) >> 16);
  sB = (int32_t)(((int64_t)sB * (98304 - resB)) >> 16);
  int32_t x = softClip(lpfA.next(sA) + lpfB.next(sB));
  int32_t dr = (drumsNext() * drumGain) >> 7;  // drums: past the synth's filters, ~16 bit

  // echo with darkened feedback; delay length glides (tape-style) when knob 6 moves
  echoLenQ8 += ((echoTarget << 8) - echoLenQ8) >> 11;
  uint32_t len = echoLenQ8 >> 8, frac = echoLenQ8 & 0xFF;
  int32_t d0 = echoBuf[(echoW - len) & (ECHO_LEN - 1)];
  int32_t d1 = echoBuf[(echoW - len - 1) & (ECHO_LEN - 1)];
  int32_t d = d0 + (((d1 - d0) * (int32_t)frac) >> 8);
  echoTone += (d - echoTone) >> 1;
  echoBuf[echoW] = (int16_t)softClip(x + ((dr * drumSend) >> 7) + ((echoTone * echoFb) >> 8));
  echoW = (echoW + 1) & (ECHO_LEN - 1);
  x += (d * echoMix) >> 8;

  int32_t out = ((x * masterVol) >> 7) + dr;  // fader 1 full = unity; drums have their own level
  int32_t a = out < 0 ? -out : out;
  if (a > peak) peak = a;
  if (a > uiPeak) uiPeak = a;

  cpuCycles += ESP.getCycleCount() - t0;
  cpuSamples++;
  return MonoOutput::fromNBit(16, softClip(out));
}

void loop() {
#if AUDIO_I2S
  vTaskDelete(nullptr);  // the audio task does the work
#else
  audioHook();
#endif
}
