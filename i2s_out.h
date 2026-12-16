// Audio out to an I2S DAC (PCM5102A), for MOZZI_OUTPUT_EXTERNAL_CUSTOM.
// Included by misso.ino after Mozzi.h when AUDIO_I2S is 1.
#pragma once
#include <driver/i2s_std.h>

static const gpio_num_t I2S_BCK = GPIO_NUM_5, I2S_WS = GPIO_NUM_6, I2S_DOUT = GPIO_NUM_7;
static i2s_chan_handle_t i2sTx = nullptr;
static int32_t i2sBuf[2 * 32];  // 32 stereo frames (1 ms), 32-bit slots (PCM5102A is happiest at BCK = 64 x rate)
static uint8_t i2sN = 0;
static volatile uint32_t i2sUnderruns = 0;
static uint32_t i2sLastUs = 0, i2sMaxGenUs = 0;  // diagnostics: longest time to make one 1 ms block  // DMA ran dry: an audible click. Shown in the alive line.

static bool IRAM_ATTR onI2sUnderrun(i2s_chan_handle_t, i2s_event_data_t *, void *) {
  i2sUnderruns++;
  return false;
}

static bool startI2s() {
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  cc.dma_desc_num = 6;
  cc.dma_frame_num = 32;   // 6 x 32 frames = 5.9 ms of buffering (+1 ms in i2sBuf): the latency the DAC adds
  cc.auto_clear = true;    // silence, not a repeated buffer, if we ever fall behind
  if (i2s_new_channel(&cc, &i2sTx, nullptr) != ESP_OK) return false;
  i2s_std_config_t sc = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MOZZI_AUDIO_RATE),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
      .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = I2S_BCK, .ws = I2S_WS, .dout = I2S_DOUT,
                   .din = I2S_GPIO_UNUSED, .invert_flags = {false, false, false}},
  };
  if (i2s_channel_init_std_mode(i2sTx, &sc) != ESP_OK) return false;
  i2s_event_callbacks_t cbs = {};
  cbs.on_send_q_ovf = onI2sUnderrun;
  i2s_channel_register_event_callback(i2sTx, &cbs, nullptr);
  return i2s_channel_enable(i2sTx) == ESP_OK;
}

// called by Mozzi's audioHook(); a full buffer blocks in the DMA write, which paces the synth
bool canBufferAudioOutput() { return true; }
void audioOutput(const AudioOutput f) {
  int32_t v = (int32_t)f.l() << 16;
  i2sBuf[i2sN++] = v;
  i2sBuf[i2sN++] = v;
  if (i2sN == sizeof i2sBuf / sizeof i2sBuf[0]) {
    size_t done;
    uint32_t t0 = micros();
    if (i2sLastUs && t0 - i2sLastUs > i2sMaxGenUs) i2sMaxGenUs = t0 - i2sLastUs;  // time to make one block
    if (i2sTx) i2s_channel_write(i2sTx, i2sBuf, sizeof i2sBuf, &done, portMAX_DELAY);
    i2sLastUs = micros();
    i2sN = 0;
  }
}
