// 808-style drum kit, synthesized: no samples. Plain C++ (no Arduino), so the same
// code runs on the board and in a host test harness.
//
// Each hit takes one of NUM_DRUMS voices. A voice is up to three parts:
//   - tone: 1 or 2 sines with a falling pitch (kick, toms, snare body, rim, claves)
//   - squares: 2 (cowbell) or the 808's 6 "metal" square waves (hats, cymbals)
//   - noise (snare, clap, hats, shakers)
// Squares and noise go through a filter (two 1-pole high-passes, then a 1-pole low-pass);
// the sines don't. Envelopes are exponential, one multiply per sample each.
// Velocity scales the level. Notes come from the General MIDI drum map (DRUM_SOUNDS).
//
// Cost: everything in drumsNext() is integer; a free voice costs a compare.
// Setting up a hit (drumHit) uses a little float, at control rate.
#pragma once
#include <stdint.h>
#include <math.h>

static const uint32_t DRUM_RATE = 32768;  // = MOZZI_AUDIO_RATE (checked in misso.ino)
static const uint8_t NUM_DRUMS = 4;       // voices; a new hit takes a free one, else the oldest

enum DrumOsc : uint8_t { DO_NONE, DO_SINE, DO_SQ, DO_METAL };

struct DrumSound {
  const char *name;       // drum:<name> in surface.json; also in available.json "drums"
  uint8_t note1, note2;   // General MIDI notes that play it (0 = none)
  uint8_t osc;            // DrumOsc
  uint8_t group;          // hits in the same group (> 0) share one voice: closed hat chokes open hat
  uint16_t f1, f2;        // Hz: the sines, or the 2 squares (DO_SQ); DO_METAL uses METAL_HZ
  uint8_t w2;             // DO_SINE: level of the second sine, of 256 (the first gets the rest)
  uint16_t sweep;         // Hz added to the sines at the hit, falling away (pitch drop)
  uint8_t sweepMs;        // its time constant
  uint8_t tone;           // level of the sines / squares, 0..255
  uint16_t toneMs;        // their decay time constant (to 37%)
  uint8_t noise;          // level of the noise, 0..255
  uint16_t noiseMs;       // its decay time constant
  uint16_t hpHz, lpHz;    // filter on squares + noise; 0 = that half off
  uint8_t gain;           // the filtered part (squares + noise) times this
  uint8_t bursts;         // clap: extra noise bursts, CLAP_GAP_MS apart; the last one gets noiseMs
};

// The kit. Note numbers are General MIDI (channel 10). Keep names in step with
// data/available.json "drums" (check_data.py checks).
static const DrumSound DRUM_SOUNDS[] = {
  //  name               notes    osc        grp f1     f2     w2   sweep sw  tone  ms    noise ms    hp      lp      gain bursts
  {"kick",            36,  0,   DO_SINE,   0,  52,    0,     0,    120,  18,  165,  170,  30,   1,    2000,   0,      3,   0},
  {"kick_deep",       35,  0,   DO_SINE,   0,  45,    0,     0,    90,   25,  165,  280,  0,    0,    0,      0,      3,   0},
  {"rim",             37,  0,   DO_SINE,   0,  455,   1667,  110,  0,    0,   110,  7,    50,   3,    1500,   0,      3,   0},
  {"snare",           38,  0,   DO_SINE,   0,  185,   330,   100,  40,   10,  105,  45,   130,  70,   1200,   9000,   3,   0},
  {"clap",            39,  0,   DO_NONE,   0,  0,     0,     0,    0,    0,   0,    0,    255,  60,   900,    2600,   4,   3},
  {"snare_bright",    40,  0,   DO_SINE,   0,  220,   400,   120,  50,   10,  100,  30,   150,  55,   2000,   0,      3,   0},
  {"tom_low_floor",   41,  0,   DO_SINE,   0,  82,    0,     0,    30,   30,  125,  160,  25,   15,   1000,   0,      3,   0},
  {"closed_hat",      42,  0,   DO_METAL,  1,  0,     0,     0,    0,    0,   255,  18,   60,   15,   7000,   0,      13,  0},
  {"tom_high_floor",  43,  0,   DO_SINE,   0,  98,    0,     0,    35,   30,  125,  150,  25,   15,   1000,   0,      3,   0},
  {"pedal_hat",       44,  0,   DO_METAL,  1,  0,     0,     0,    0,    0,   200,  10,   40,   8,    7000,   0,      13,  0},
  {"tom_low",         45,  0,   DO_SINE,   0,  117,   0,     0,    40,   30,  125,  140,  25,   15,   1000,   0,      3,   0},
  {"open_hat",        46,  0,   DO_METAL,  1,  0,     0,     0,    0,    0,   255,  170,  60,   150,  7000,   0,      14,  0},
  {"tom_low_mid",     47,  0,   DO_SINE,   0,  139,   0,     0,    48,   30,  125,  130,  25,   15,   1000,   0,      3,   0},
  {"tom_hi_mid",      48,  0,   DO_SINE,   0,  165,   0,     0,    56,   30,  125,  120,  25,   15,   1000,   0,      3,   0},
  {"crash",           49,  0,   DO_METAL,  0,  0,     0,     0,    0,    0,   230,  450,  130,  380,  4500,   0,      5,   0},
  {"tom_high",        50,  0,   DO_SINE,   0,  196,   0,     0,    66,   30,  125,  110,  25,   15,   1000,   0,      3,   0},
  {"ride",            51,  59,  DO_METAL,  0,  0,     0,     0,    0,    0,   190,  700,  45,   300,  3000,   9000,   4,   0},
  {"ride_bell",       53,  0,   DO_METAL,  0,  0,     0,     0,    0,    0,   255,  350,  0,    0,    1800,   6000,   3,   0},
  {"tambourine",      54,  0,   DO_METAL,  0,  0,     0,     0,    0,    0,   150,  90,   150,  80,   7500,   0,      10,  0},
  {"splash",          55,  0,   DO_METAL,  0,  0,     0,     0,    0,    0,   230,  150,  120,  120,  5500,   0,      6,   0},
  {"cowbell",         56,  0,   DO_SQ,     0,  540,   800,   0,    0,    0,   117,  60,   0,    0,    600,    2700,   3,   0},
  {"crash2",          57,  0,   DO_METAL,  0,  0,     0,     0,    0,    0,   230,  550,  130,  450,  3800,   0,      4,   0},
  {"bongo_high",      60,  0,   DO_SINE,   0,  400,   0,     0,    60,   15,  105,  45,   0,    0,    0,      0,      3,   0},
  {"bongo_low",       61,  0,   DO_SINE,   0,  300,   0,     0,    45,   15,  105,  60,   0,    0,    0,      0,      3,   0},
  {"conga_mute",      62,  0,   DO_SINE,   0,  340,   0,     0,    40,   15,  105,  30,   0,    0,    0,      0,      3,   0},
  {"conga_high",      63,  0,   DO_SINE,   0,  330,   0,     0,    35,   15,  105,  90,   0,    0,    0,      0,      3,   0},
  {"conga_low",       64,  0,   DO_SINE,   0,  240,   0,     0,    30,   15,  105,  110,  0,    0,    0,      0,      3,   0},
  {"cabasa",          69,  0,   DO_NONE,   0,  0,     0,     0,    0,    0,   0,    0,    200,  30,   5000,   0,      3,   0},
  {"maracas",         70,  0,   DO_NONE,   0,  0,     0,     0,    0,    0,   0,    0,    200,  15,   6000,   0,      4,   0},
  {"claves",          75,  0,   DO_SINE,   0,  2500,  0,     0,    0,    0,   88,   18,   0,    0,    0,      0,      3,   0},
  {"wood_high",       76,  0,   DO_SINE,   0,  1600,  0,     0,    100,  5,   88,   22,   0,    0,    0,      0,      3,   0},
  {"wood_low",        77,  0,   DO_SINE,   0,  1150,  0,     0,    80,   5,   88,   25,   0,    0,    0,      0,      3,   0},
};
static const uint8_t NUM_DRUM_SOUNDS = sizeof DRUM_SOUNDS / sizeof DRUM_SOUNDS[0];

// the 808's six square oscillators (hats and cymbals)
static const float METAL_HZ[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};
static const uint8_t CLAP_GAP_MS = 10;

static int drumIndex(const char *name) {  // sound by name, -1 if none
  for (uint8_t i = 0; i < NUM_DRUM_SOUNDS; i++) {
    const char *a = DRUM_SOUNDS[i].name, *b = name;
    while (*a && *a == *b) { a++; b++; }
    if (!*a && !*b) return i;
  }
  return -1;
}

static int drumForNote(uint8_t note) {  // sound for a GM drum note, -1 = silent
  for (uint8_t i = 0; i < NUM_DRUM_SOUNDS; i++)
    if (note && (DRUM_SOUNDS[i].note1 == note || DRUM_SOUNDS[i].note2 == note)) return i;
  return -1;
}

struct DrumVoice {
  uint8_t sound = 0;  // index + 1 into DRUM_SOUNDS; 0 = free
  uint8_t osc = DO_NONE, bursts = 0;
  uint16_t burstLeft = 0;      // samples to the next clap burst
  uint32_t age = 0;
  uint32_t ph[6] = {0}, inc[6] = {0};
  uint32_t pd = 0, pK = 0;     // pitch drop: added to inc[0..1], decays by pK
  uint32_t tAmp = 0, tK = 0;   // tone envelope (Q32) and its per-sample factor
  uint32_t nAmp = 0, nK = 0;   // noise envelope
  uint32_t nAmp0 = 0, nKTail = 0;
  int32_t w1 = 256, w2 = 0;    // the two sines' levels, of 256
  int32_t l1 = 0, l2 = 0, l3 = 0, a1 = 0, a3 = 16384;  // filter states and coefficients (Q14)
  int32_t gain = 3;            // the filter's output times this
};

static DrumVoice drums[NUM_DRUMS];
static uint32_t drumCounter = 0;
static uint32_t drumNoise = 0x12345678;
static float drumTune = 1.0f;   // drum_tune: pitch ratio for every sound
static float drumDecay = 1.0f;  // drum_decay: decay time scale

static inline uint32_t mulQ32(uint32_t a, uint32_t b) { return (uint32_t)(((uint64_t)a * b) >> 32); }

static uint32_t decayK(float ms) {  // per-sample Q32 factor that falls to 1/e in ms
  float n = ms * (DRUM_RATE / 1000.0f);
  if (n < 2) n = 2;
  return 0xFFFFFFFFu - (uint32_t)(4294967296.0f / n);  // 1 - 1/n ~ exp(-1/n)
}

static int32_t onePole(float hz) {  // Q14 coefficient of a 1-pole low-pass at hz
  if (hz <= 0) return 0;
  float a = 1.0f - expf(-6.2831853f * hz / DRUM_RATE);
  return (int32_t)(a * 16384.0f + 0.5f);
}

static inline uint32_t hzInc(float hz) {  // phase increment, 2^32 = one cycle per sample
  float x = hz * (4294967296.0f / DRUM_RATE) * drumTune;
  return x >= 4294967040.0f ? 0xFFFFFF00u : (uint32_t)x;
}

// one hit: sound index s, velocity 1..127
static void drumHit(uint8_t s, uint8_t vel) {
  if (s >= NUM_DRUM_SOUNDS || !vel) return;
  const DrumSound &ds = DRUM_SOUNDS[s];
  // same sound or same choke group: that voice; else a free one; else the oldest
  DrumVoice *v = nullptr;
  for (auto &d : drums)
    if (d.sound && (d.sound == s + 1 || (ds.group && DRUM_SOUNDS[d.sound - 1].group == ds.group))) { v = &d; break; }
  if (!v) for (auto &d : drums) if (!d.sound) { v = &d; break; }
  if (!v) { v = &drums[0]; for (auto &d : drums) if (d.age < v->age) v = &d; }

  DrumVoice &d = *v;
  d.sound = 0;  // audio runs in the same task, but keep it quiet while we set up
  d.osc = ds.osc;
  d.age = ++drumCounter;
  uint32_t velQ = (uint32_t)vel << 17;  // 127 << 17 ~ 2^24; times 0..255 ~ 2^32
  d.tAmp = ds.tone * velQ;
  d.tK = decayK(ds.toneMs * drumDecay);
  d.nAmp0 = ds.noise * velQ;
  d.nAmp = d.nAmp0;
  d.nKTail = decayK(ds.noiseMs * drumDecay);
  d.bursts = ds.bursts;
  d.burstLeft = CLAP_GAP_MS * DRUM_RATE / 1000;
  d.nK = ds.bursts ? decayK(2.5f) : d.nKTail;
  if (ds.osc == DO_SINE) {
    d.ph[0] = d.ph[1] = 0;  // sines start at 0: every kick the same
    d.inc[0] = hzInc(ds.f1);
    d.inc[1] = ds.f2 ? hzInc(ds.f2) : 0;
    d.w2 = ds.f2 ? ds.w2 : 0;
    d.w1 = 256 - d.w2;
    d.pd = hzInc(ds.sweep);
    d.pK = decayK(ds.sweepMs);
  } else if (ds.osc == DO_SQ) {
    d.inc[0] = hzInc(ds.f1);
    d.inc[1] = hzInc(ds.f2);
  } else if (ds.osc == DO_METAL) {
    for (uint8_t i = 0; i < 6; i++) d.inc[i] = hzInc(METAL_HZ[i]);  // phases run on: each hit a little different
  }
  d.a1 = onePole(ds.hpHz);
  d.a3 = ds.lpHz ? onePole(ds.lpHz) : 16384;
  d.l1 = d.l2 = d.l3 = 0;
  d.gain = ds.gain;
  d.sound = s + 1;
}

static void drumsSilence() {  // fade every drum out in a few ms
  for (auto &d : drums) { d.tK = d.nK = d.nKTail = decayK(3); d.bursts = 0; }
}

// control rate: free the voices that have died away (below about -48 dB)
static uint8_t drumsUpdate() {
  uint8_t active = 0;
  for (auto &d : drums) {
    if (!d.sound) continue;
    if (d.tAmp < (1u << 24) && d.nAmp < (1u << 24) && !d.bursts) d.sound = 0;
    else active++;
  }
  return active;
}

// -32768..32767 sine of a 32-bit phase: parabola + one correction step (~0.1% off)
static inline __attribute__((always_inline)) int32_t sine16(uint32_t ph) {
  int32_t x = (int32_t)ph >> 16;  // -pi..pi
  int32_t ax = x < 0 ? -x : x;
  int32_t y = (x * (32768 - ax)) >> 13;
  int32_t ay = y < 0 ? -y : y;
  return y + (((((y * ay) >> 15) - y) * 7373) >> 15);  // 0.225 (y|y| - y)
}

// audio rate: the sum of every drum, about 16 bit
static inline int32_t drumsNext() {
  drumNoise ^= drumNoise << 13;  // xorshift32
  drumNoise ^= drumNoise >> 17;
  drumNoise ^= drumNoise << 5;
  int32_t nz = (int32_t)drumNoise >> 16;  // -32768..32767
  int32_t bus = 0;
  for (auto &d : drums) {
    if (!d.sound) continue;
    int32_t ta = d.tAmp >> 16, na = d.nAmp >> 16;  // 0..65535
    d.tAmp = mulQ32(d.tAmp, d.tK);
    d.nAmp = mulQ32(d.nAmp, d.nK);
    if (d.bursts && --d.burstLeft == 0) {  // clap: the next burst
      d.nAmp = d.nAmp0;
      if (--d.bursts) d.burstLeft = CLAP_GAP_MS * DRUM_RATE / 1000;
      else d.nK = d.nKTail;
    }
    int32_t fin = (nz * na) >> 18;  // into the filter, +-8191
    int32_t y = 0;                  // past the filter
    switch (d.osc) {
      case DO_SINE: {
        d.pd = mulQ32(d.pd, d.pK);
        d.ph[0] += d.inc[0] + d.pd;
        int32_t s = sine16(d.ph[0]);
        if (d.w2) {
          d.ph[1] += d.inc[1] + (d.pd >> 1);
          s = (s * d.w1 + sine16(d.ph[1]) * d.w2) >> 8;
        }
        y = (s * ta) >> 16;
        break;
      }
      case DO_SQ: {  // two squares: -2..0 -> +-8190
        int32_t sq = ((int32_t)(d.ph[0] += d.inc[0]) >> 31) + ((int32_t)(d.ph[1] += d.inc[1]) >> 31);
        fin += (((sq * 2 + 2) * 4095) * ta) >> 16;
        break;
      }
      case DO_METAL: {  // six squares: -6..0 -> +-8190
        int32_t sq = 0;
        for (uint8_t i = 0; i < 6; i++) sq += (int32_t)(d.ph[i] += d.inc[i]) >> 31;
        fin += (((sq * 2 + 6) * 1365) * ta) >> 16;
        break;
      }
    }
    if (na || d.osc >= DO_SQ) {  // filter: 2 x high-pass, then low-pass (a3 = 16384: off)
      d.l1 += ((fin - d.l1) * d.a1) >> 14;
      int32_t h = fin - d.l1;
      d.l2 += ((h - d.l2) * d.a1) >> 14;
      h -= d.l2;
      d.l3 += ((h - d.l3) * d.a3) >> 14;
      y += d.l3 * d.gain;
    }
    bus += y;
  }
  return bus;
}
