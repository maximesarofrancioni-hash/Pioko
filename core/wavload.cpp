// wavload.cpp - see wavload.h
#include "wavload.h"
#include <math.h>
#include <string.h>

namespace {

enum { kHead, kChunk, kFmt, kData, kSkip, kDone, kError };

struct
{
    float *dst;
    int cap, written;
    float dstRate;
    int state;
    uint8_t buf[128];			// a header, the fmt chunk, or one frame being assembled
    int have, want;
    uint32_t left;			// bytes left in the current chunk
    bool pad;				// the chunk has an odd size: one byte of padding after it
    bool gotFmt;
    int format, channels, rate, bits, align;	// format: 1 integer PCM, 3 float
    long srcFrames;
    bool truncated;
    const char *error;
    // the resampler: the last four source samples, the next output's position in source samples
    float x[4];
    long k;				// source samples pushed
    double pos, step;
    // the low pass ahead of it (downsampling only): an 8-pole Butterworth, four biquads
    bool lp;
    struct { float b0, b1, b2, a1, a2, z1, z2; } bq[4];
} W;

uint32_t U32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
uint16_t U16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

bool Fail(const char *why) { W.error = why; W.state = kError; return false; }

void Emit(float v)
{
    if (W.written >= W.cap) { W.truncated = true; W.state = kDone; return; }
    W.dst[W.written++] = v;
}

// one source sample in: the outputs whose 4 points are now known
void Push(float s)
{
    if (W.lp)
        for (auto &q : W.bq)
        {
            const float y = q.b0 * s + q.z1;
            q.z1 = q.b1 * s - q.a1 * y + q.z2;
            q.z2 = q.b2 * s - q.a2 * y;
            s = y;
        }
    W.x[0] = W.x[1]; W.x[1] = W.x[2]; W.x[2] = W.x[3]; W.x[3] = s;
    const long k = W.k++;		// x[0..3] are source samples k-3 .. k: the outputs at k-2 <= pos < k-1 can be made
    while (W.state != kDone && W.pos < (double)(k - 1))
    {
        const double f = W.pos - floor(W.pos);
        const float xm = W.x[0], x0 = W.x[1], x1 = W.x[2], x2 = W.x[3], t = (float)f;
        const float c1 = 0.5f * (x1 - xm), c2 = xm - 2.5f * x0 + 2.f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
        Emit(((c3 * t + c2) * t + c1) * t + x0);
        W.pos += W.step;
    }
}

float Sample(const uint8_t *p)
{
    switch (W.bits)
    {
    case 8: return ((int)p[0] - 128) / 128.f;
    case 16: return (int16_t)U16(p) / 32768.f;
    case 24: { int32_t v = (int32_t)(p[0] << 8 | p[1] << 16 | (uint32_t)p[2] << 24) >> 8; return v / 8388608.f; }
    case 32:
        if (W.format == 3) { uint32_t u = U32(p); float f; memcpy(&f, &u, 4); return f == f ? f : 0.f; }
        return (int32_t)U32(p) / 2147483648.f;
    case 64:
    {
        uint64_t u = U32(p) | (uint64_t)U32(p + 4) << 32; double d; memcpy(&d, &u, 8);
        return d == d ? (float)d : 0.f;
    }
    }
    return 0.f;
}

void Frame(const uint8_t *p)
{
    const int bytes = W.bits / 8;
    float s = 0.f;
    for (int c = 0; c < W.channels; ++c) s += Sample(p + c * bytes);
    W.srcFrames++;
    Push(s / W.channels);
}

bool ParseFmt()
{
    const uint8_t *p = W.buf;
    W.format = U16(p); W.channels = U16(p + 2); W.rate = (int)U32(p + 4); W.align = U16(p + 12); W.bits = U16(p + 14);
    if (W.format == 0xfffe && W.have >= 26) W.format = U16(p + 24);	// extensible: the sub-format's first two bytes
    if (W.format != 1 && W.format != 3) return Fail("not PCM or float (compressed WAVs are not read)");
    if (W.channels < 1 || W.channels > 16) return Fail("unsupported channel count");
    if (W.rate < 1000 || W.rate > 768000) return Fail("unsupported sample rate");
    const bool ok = W.format == 1 ? (W.bits == 8 || W.bits == 16 || W.bits == 24 || W.bits == 32) : (W.bits == 32 || W.bits == 64);
    if (!ok) return Fail("unsupported bit depth");
    if (W.align != W.channels * W.bits / 8 || W.align > (int)sizeof W.buf) return Fail("unsupported frame layout");
    W.gotFmt = true;
    W.step = (double)W.rate / W.dstRate;
    W.lp = W.rate > W.dstRate * 1.01f;
    if (W.lp)				// RBJ low passes at 0.4 of the new rate, the 8th-order Butterworth's four Qs
    {
        static const double kQ[4] = {0.50980, 0.60134, 0.89998, 2.56292};
        const double w = 2.0 * 3.14159265358979 * 0.4 * W.dstRate / W.rate, cw = cos(w);
        for (int i = 0; i < 4; ++i)
        {
            const double al = sin(w) / (2.0 * kQ[i]), a0 = 1.0 + al;
            auto &q = W.bq[i];
            q.b0 = (float)((1.0 - cw) / 2.0 / a0); q.b1 = (float)((1.0 - cw) / a0); q.b2 = q.b0;
            q.a1 = (float)(-2.0 * cw / a0); q.a2 = (float)((1.0 - al) / a0);
        }
    }
    return true;
}

} // namespace

extern "C" {

void pyoko_wav_begin(float *dst, int capacityFrames, float dstRate)
{
    memset(&W, 0, sizeof W);
    W.dst = dst; W.cap = capacityFrames < 0 ? 0 : capacityFrames; W.dstRate = dstRate > 0.f ? dstRate : 44100.f;
    W.state = kHead; W.want = 12;
    W.pos = 0.0; W.k = 0;		// x[3] holds source sample k once pushed; the first output waits for samples 0..2
}

int pyoko_wav_feed(const uint8_t *p, int n)
{
    while (n > 0)
    {
        switch (W.state)
        {
        case kHead: case kChunk:
            while (n > 0 && W.have < W.want) { W.buf[W.have++] = *p++; --n; }
            if (W.have < W.want) return 1;
            W.have = 0;
            if (W.state == kHead)
            {
                if (memcmp(W.buf, "RIFF", 4) || memcmp(W.buf + 8, "WAVE", 4)) return Fail("not a WAV file"), 0;
                W.state = kChunk; W.want = 8;
                break;
            }
            W.left = U32(W.buf + 4); W.pad = W.left & 1;
            if (!memcmp(W.buf, "fmt ", 4)) { W.state = kFmt; W.want = (int)(W.left < 40 ? W.left : 40); }
            else if (!memcmp(W.buf, "data", 4))
            {
                if (!W.gotFmt) return Fail("data before its format"), 0;
                W.state = kData; W.want = W.align;
            }
            else W.state = kSkip;
            break;
        case kFmt:
        {
            const int c = W.want - W.have < n ? W.want - W.have : n;
            memcpy(W.buf + W.have, p, (size_t)c); W.have += c; p += c; n -= c; W.left -= (uint32_t)c;
            if (W.have < W.want) return 1;
            if (W.want < 16 || !ParseFmt()) return Fail(W.error ? W.error : "bad format chunk"), 0;
            W.have = 0; W.state = kSkip;		// the rest of the chunk, if longer than 40 bytes
            break;
        }
        case kData:
            while (n > 0 && W.left > 0 && W.state == kData)
            {
                W.buf[W.have++] = *p++; --n; --W.left;
                if (W.have == W.align) { W.have = 0; Frame(W.buf); }
            }
            if (W.state == kData && W.left == 0) { W.state = W.pad ? kSkip : kChunk; W.left = W.pad ? 1 : 0; W.pad = false; W.have = 0; W.want = 8; }
            break;
        case kSkip:
        {
            const uint32_t c = W.left < (uint32_t)n ? W.left : (uint32_t)n;
            p += c; n -= (int)c; W.left -= c;
            if (W.left == 0)
            {
                if (W.pad) { W.left = 1; W.pad = false; break; }
                W.state = kChunk; W.have = 0; W.want = 8;
            }
            break;
        }
        case kDone: return 1;			// (the memory is full: the rest is not needed)
        default: return 0;
        }
    }
    return W.state != kError;
}

int pyoko_wav_end(void)
{
    if (W.state == kError) return -1;
    if (W.srcFrames == 0) { W.error = W.gotFmt ? "no audio in it" : "not a WAV file"; return -1; }
    // the tail: as many outputs as the file's length at the new rate, the last points read past its end as silence
    const long want = (long)((double)W.srcFrames / W.step + 0.5);
    for (int i = 0; i < 4 && W.state != kDone && W.written < want; ++i) Push(0.f);
    if (W.written > want && !W.truncated) W.written = (int)want;
    return W.written;
}

const char *pyoko_wav_error(void) { return W.error ? W.error : ""; }

void pyoko_wav_info(int *rate, int *channels, int *bits, int *srcFrames, int *truncated)
{
    if (rate) *rate = W.rate;
    if (channels) *channels = W.channels;
    if (bits) *bits = W.bits;
    if (srcFrames) *srcFrames = (int)W.srcFrames;
    if (truncated) *truncated = W.truncated ? 1 : 0;
}

} // extern "C"
