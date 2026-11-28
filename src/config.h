// config.h - Pyoko's Pi 4 kernel: build-time settings
#pragma once

#define SAMPLE_RATE      44100  // the engine's rate (core/config/audio_config.h), the SP-303 Vinyl Sim's
#define CHUNK_SIZE       256    // I2S DMA chunk in samples (L+R words): 128 frames = 2.7 ms
#define QUEUE_FRAMES     768    // write queue: 16 ms. Lower = less latency, more underrun risk

// Buttons to GND (internal pull-ups). Set to 0 to disable.
#define PIN_NEXT_PRESET  17     // physical pin 11: track 1's next osc440 preset
#define PIN_PLAY         27     // physical pin 13: play / pause

// sampler memory: mono float frames, from the heap. 16 M frames = 64 MB = 6.3 min at 44.1 kHz.
#define SAMPLER_FRAMES   (16u << 20)

// the display: Waveshare ESP32-S3-Touch-AMOLED-2.41 running esp32/, over SPI0 (SCLK GPIO11 pin 23, MOSI GPIO10 pin 19,
// CE0 GPIO8 pin 24) with its HANDSHAKE line on PIN_HANDSHAKE. Set DISPLAY_LINK to 0 to leave SPI0 alone.
#define DISPLAY_LINK     1
#define PIN_HANDSHAKE    25     // physical pin 22
#define DISPLAY_FPS      30
