// wavload.h - a WAV file into a sampler's memory, streamed: the Pi reads its SD card a piece at a time, so the file
// never has to be in memory whole. PCM 8 / 16 / 24 / 32-bit and 32 / 64-bit float, plain or WAVE_FORMAT_EXTENSIBLE,
// any number of channels (mixed to mono), any rate (resampled to the engine's: 4-point Hermite, with an 8-pole low pass
// at 0.4 of the new rate ahead of it when the file's rate is higher, against aliasing). Chunks it does not need are skipped; it stops at the
// end of the data chunk or of the memory.
//   pyoko_wav_begin (dst, capacity, rate); pyoko_wav_feed (bytes, n) for each piece, in order, until it returns 0 (not
//   a WAV it can read: pyoko_wav_error says why) or the file ends; pyoko_wav_end () -> the frames written (-1: failed)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void pyoko_wav_begin(float *dst, int capacityFrames, float dstRate);
int pyoko_wav_feed(const uint8_t *bytes, int n);
int pyoko_wav_end(void);
const char *pyoko_wav_error(void);
// what the file was: its rate, channels, bits, frames in it (after pyoko_wav_end), and 1 when the memory cut it short
void pyoko_wav_info(int *rate, int *channels, int *bits, int *srcFrames, int *truncated);

#ifdef __cplusplus
}
#endif
