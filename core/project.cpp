// project.cpp - a project as one file (see project.h). Only the engine's C API: whatever it can set, a project keeps.
#include "project.h"
#include "engine.h"
#include "scenes.h"
#include <string.h>

namespace {

enum Fam
{
    kSlotInst = 1, kSlot, kSet, kWaveCfg, kWaveEuclid, kWave, kLanePreset, kSmp, kDrum, kTrk, kMod, kVin, kSend, kBus,
    kMaster, kPatSeq, kPatStep, kLfo, kPat, kPerf
};
enum { kVersion = 1, kBuf = 1 << 18, kMaxRec = 1 << 16, kNames = 3, kNameLen = 32, kAudioPiece = 1 << 16 };

struct Rec { uint8_t fam, a; uint16_t key; float v; };
static_assert(sizeof(Rec) == 8, "8-byte records");

uint8_t g_buf[kBuf];
Rec g_rec[kMaxRec];
int g_nRec = 0;
char g_names[kNames][kNameLen];

void Put(int fam, int a, int key, float v)
{
    if (g_nRec < kMaxRec) g_rec[g_nRec++] = {(uint8_t)fam, (uint8_t)a, (uint16_t)key, v};
}
void W32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
uint32_t R32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// the keys each family has (the getters' and setters' shared numbering, engine.cpp)
const int kSlotKeys[] = {2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 20, 21, 22, 23};
const int kBusKeys[] = {2, 3, 4, 5, 7, 10, 11, 12, 13, 20, 21, 22, 23};
const int kModCount[6] = {5, 11, 7, 17, 4, 4};
const int kSendCount[3] = {3, 5, 3};
const int kTracks[] = {3, 6, 9, 10};
// a step's keys and what a fresh step has (StepTrig's defaults): only what differs is kept
const int kStepKeys[] = {0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 20, 21, 22, 23};
const float kStepDef[] = {0.f, 0.f, 0.8f, 1.f, 0.f, 0.f, 0.f, 1.f, -1.f, -1.f, -1.f, -1.f, 0.f, 0.f, 0.f, 0.f};

void Collect()
{
    g_nRec = 0;
    fl_settle();
    // the machines in the slots: all cleared, then each slot's instance (so instance numbers come back as they were)
    for (int s = 1; s <= 8; ++s) Put(kSlotInst, s, 1, 0.f);
    for (int s = 1; s <= 8; ++s) Put(kSlotInst, s, 1, fl_slot_get(s, 1));
    for (int s = 1; s <= 8; ++s) for (int k : kSlotKeys) Put(kSlot, s, k, fl_slot_get(s, k));
    Put(kSet, 0, 4, fl_get(4)); Put(kSet, 0, 7, fl_get(7));
    const int np = fl_wave_params();
    for (int l = 0; l < 2; ++l)
    {
        fl_wave_sel(l);
        for (int k = 0; k <= 5; ++k) Put(kWaveCfg, l, k, fl_wave_cfg_get(k));
        for (int k = 6; k <= 8; ++k) Put(kWaveEuclid, l, k, fl_wave_cfg_get(k));
        for (int id = 0; id < np; ++id) Put(kWave, l, id, fl_wave_get(id));
        Put(kLanePreset, l, 0, (float)pyoko_lane_preset(l));
    }
    fl_wave_sel(0);
    for (int j = 0; j < 2; ++j) { fl_smp_sel(j); for (int k = 0; k <= 36; ++k) Put(kSmp, j, k, fl_smp_get(k)); }
    fl_smp_sel(0);
    for (int m = 0; m < 2; ++m) { fl_drum_sel(m); for (int v = 0; v < 4; ++v) for (int k = 0; k < 10; ++k) Put(kDrum, m * 4 + v, k, fl_drum_get(v, k)); }
    fl_drum_sel(0);
    for (int t : kTracks) for (int k = 0; k <= 32; ++k) Put(kTrk, t, k, fl_trk_get(t, k));
    for (int k = 0; k <= 60; ++k) Put(kTrk, 7, k, fl_trk_get(7, k));
    for (int g = 0; g < 6; ++g) for (int k = 0; k < kModCount[g]; ++k) Put(kMod, g, k, fl_mod_get(g, k));
    for (int k = 0; k <= 6; ++k) Put(kVin, 0, k, fl_get(30 + k));
    for (int f = 0; f < 3; ++f) for (int k = 0; k < kSendCount[f]; ++k) Put(kSend, f, k, fl_send_get(f, k));
    for (int b = 1; b <= 2; ++b) for (int k : kBusKeys) Put(kBus, b, k, fl_bus_get(b, k));
    for (int k = 0; k <= 3; ++k) Put(kMaster, 0, k, fl_master_get(k));
    for (int p = 0; p < 4; ++p)
        for (int s = 1; s <= 8; ++s)
        {
            for (int k = 0; k <= 2; ++k) Put(kPatSeq, p * 16 + s, k, fl_pseq_get(p, s, k));
            for (int i = 0; i < 64; ++i)
                for (int j = 0; j < (int)(sizeof kStepKeys / sizeof *kStepKeys); ++j)
                {
                    const float v = fl_pstep_get(p, s, i, kStepKeys[j]);
                    if (v != kStepDef[j]) Put(kPatStep, p * 16 + s, i * 32 + kStepKeys[j], v);
                }
        }
    for (int s = 1; s <= 8; ++s) for (int n = 0; n < 2; ++n) for (int k = 0; k <= 6; ++k) Put(kLfo, s * 2 + n, k, fl_lfo_get(s, n, k));
    // the performance scenes (every entry, the empty ones too: they replace the defaults) and the fader
    for (int sc = 0; sc < 2; ++sc) for (int i = 0; i < 24; ++i) for (int f = 0; f < 3; ++f) Put(kPerf, sc * 32 + i, f, fl_perf_get(sc, i, f));
    Put(kPerf, 255, 0, fl_perf_get(-1, 0, 0));
    for (int k = 10; k < 10 + (int)fl_pat_get(3); ++k) Put(kPat, 0, k, fl_pat_get(k));
    Put(kPat, 0, 3, fl_pat_get(3));
    Put(kPat, 0, 2, fl_pat_get(2));
    Put(kPat, 0, 100, fl_seq_get(0, 9));
    Put(kPat, 0, 101, fl_pat_get(0));		// last: the pattern playing
    fl_unsettle();
}

void Apply(const Rec &r)
{
    static float euc[2][3];
    const int a = r.a, k = r.key;
    const float v = r.v;
    switch (r.fam)
    {
    case kSlotInst: case kSlot: fl_slot_set(a, k, v); break;
    case kSet: fl_set(k, v); break;
    case kWaveCfg: fl_wave_sel(a); fl_wave_cfg(k, v); fl_wave_sel(0); break;
    case kWaveEuclid:
        if (a > 1 || k < 6 || k > 8) break;
        fl_wave_sel(a);
        for (int i = 0; i < 3; ++i) euc[a][i] = fl_wave_cfg_get(6 + i);
        euc[a][k - 6] = v;
        fl_wave_euclid((int)euc[a][0], (int)euc[a][1], (int)euc[a][2]);
        fl_wave_sel(0);
        break;
    case kWave: fl_wave_sel(a); if (fl_wave_get(k) != v) fl_wave_set(k, v); fl_wave_sel(0); break;   // (as a preset does)
    case kLanePreset: pyoko_lane_preset_mark(a, (int)v); break;
    case kSmp: if (k != 37) { fl_smp_sel(a); fl_smp_set(k, v); fl_smp_sel(0); } break;
    case kDrum: fl_drum_sel(a / 4); fl_drum_set(a % 4, k, v); fl_drum_sel(0); break;
    case kTrk: fl_trk_set(a, k, v); break;
    case kMod: fl_mod_set(a, k, v); break;
    case kVin: fl_vin_set(k, v); break;
    case kSend: fl_send_set(a, k, v); break;
    case kBus: fl_bus_set(a, k, v); break;
    case kMaster: fl_master_set(k, v); break;
    case kPatSeq: fl_pseq_set(a / 16, a % 16, k, v); break;
    case kPatStep: fl_pstep_set(a / 16, a % 16, k / 32, k % 32, v); break;
    case kLfo: fl_lfo_set(a / 2, a % 2, k, v); break;
    case kPerf: if (a == 255) fl_perf_set(-1, 0, k, v); else fl_perf_set(a / 32, a % 32, k, v); break;
    case kPat:
        if (k == 100) fl_seq_set(0, 9, v);
        else if (k == 101) fl_pat_set(1, v);
        else fl_pat_set(k, v);
        break;
    }
}

// ---- saving: the header and PARM, NAME, each sampler's audio, END, filled into the buffer as far as it goes
int g_stage = 0, g_off = 0;
float g_scale = 1.f;		// the audio chunk being written: its peak (1 at least), stored first

// ---- loading: a small parser fed piece by piece
struct
{
    int state;				// 0 the file's header, 1 a chunk's header, 2 its data, 3 failed
    uint8_t pend[12];
    int pendN, want;
    char tag[4];
    uint32_t size, off;
    bool reset;
    uint8_t carry; bool hasCarry;	// an int16 split between two pieces
    uint8_t scaleB[4]; float scale;	// the audio chunk's scale (its first 4 bytes)
    int frames[2], smp;
    uint32_t parmN;
} L;

void ChunkStart()
{
    L.off = 0; L.hasCarry = false; L.smp = -1;
    if (!memcmp(L.tag, "SMPA", 4)) L.smp = 0;
    else if (!memcmp(L.tag, "SMPB", 4)) L.smp = 1;
    if (L.smp >= 0) L.frames[L.smp] = 0;
}

void ChunkByte(const uint8_t *p, int n)
{
    if (!memcmp(L.tag, "PARM", 4))
    {
        uint8_t *dst = (uint8_t *)g_rec;
        for (int i = 0; i < n; ++i) if (L.parmN < sizeof g_rec) dst[L.parmN++] = p[i];
    }
    else if (!memcmp(L.tag, "NAME", 4))
    {
        for (int i = 0; i < n; ++i) { uint32_t o = L.off + i; if (o < sizeof g_names) ((char *)g_names)[o] = (char)p[i]; }
    }
    else if (L.smp >= 0)
    {
        int i = 0;
        while (L.off + i < 4 && i < n) { L.scaleB[L.off + i] = p[i]; ++i; }
        if (L.off + i == 4 && L.off < 4) { uint32_t u = R32(L.scaleB); memcpy(&L.scale, &u, 4); if (!(L.scale > 0.f) || L.scale > 1e6f) L.scale = 1.f; }
        fl_smp_sel(L.smp);
        float *ram = fl_smp_ram();
        const int cap = fl_smp_cap();
        const float k = L.scale / 32767.f;
        auto put = [&](uint8_t lo, uint8_t hi) {
            int &f = L.frames[L.smp];
            if (f < cap) ram[f] = (float)(int16_t)(lo | hi << 8) * k;
            ++f;
        };
        if (L.hasCarry && i < n) { put(L.carry, p[i]); ++i; L.hasCarry = false; }
        for (; i + 1 < n; i += 2) put(p[i], p[i + 1]);
        if (i < n) { L.carry = p[i]; L.hasCarry = true; }
        fl_smp_sel(0);
    }
    L.off += n;
}

} // namespace

extern "C" {

uint8_t *pyoko_proj_buf(void) { return g_buf; }
int pyoko_proj_buf_size(void) { return kBuf; }
char *pyoko_proj_name(int i) { return g_names[i < 0 ? 0 : i >= kNames ? kNames - 1 : i]; }

void pyoko_proj_save_begin(void)
{
    Collect();
    g_stage = 0; g_off = 0;
}

int pyoko_proj_save_next(void)
{
    int n = 0;
    for (;;)
    {
        const int room = kBuf - n;
        switch (g_stage)
        {
        case 0:			// the header, PARM's header
            memcpy(g_buf, "PYOKOPRJ", 8); W32(g_buf + 8, kVersion);
            memcpy(g_buf + 12, "PARM", 4); W32(g_buf + 16, (uint32_t)(g_nRec * sizeof(Rec)));
            n = 20; g_stage = 1; g_off = 0;
            break;
        case 1:			// the records (little-endian: as they are in memory on the Pi, in WebAssembly and on x86)
        {
            const int total = g_nRec * (int)sizeof(Rec), c = total - g_off < room ? total - g_off : room;
            memcpy(g_buf + n, (const uint8_t *)g_rec + g_off, (size_t)c);
            n += c; g_off += c;
            if (g_off < total) return n;
            g_stage = 2;
            break;
        }
        case 2:
            if (room < 8 + (int)sizeof g_names) return n;
            for (int i = 0; i < kNames; ++i) g_names[i][kNameLen - 1] = 0;
            memcpy(g_buf + n, "NAME", 4); W32(g_buf + n + 4, sizeof g_names); memcpy(g_buf + n + 8, g_names, sizeof g_names);
            n += 8 + (int)sizeof g_names; g_stage = 3; g_off = -1;
            break;
        case 3: case 4:		// the samplers: the chunk's header and scale, then their frames as int16
        {
            const int j = g_stage - 3;
            fl_smp_sel(j);
            const float *ram = fl_smp_ram();
            const int len = fl_smp_len();
            if (g_off < 0)
            {
                if (room < 12) { fl_smp_sel(0); return n; }
                float peak = 1.f;
                for (int i = 0; i < len; ++i) { float x = ram[i] < 0.f ? -ram[i] : ram[i]; if (x > peak) peak = x; }
                uint32_t u; memcpy(&u, &peak, 4);
                memcpy(g_buf + n, j ? "SMPB" : "SMPA", 4); W32(g_buf + n + 4, 4u + 2u * (uint32_t)len); W32(g_buf + n + 8, u);
                n += 12; g_off = 0;
                g_scale = peak;
            }
            const float k = 32767.f / g_scale;
            int c = (kBuf - n) / 2;
            if (c > len - g_off) c = len - g_off;
            for (int i = 0; i < c; ++i)
            {
                float x = ram[g_off + i] * k;
                int s = (int)(x < 0.f ? x - 0.5f : x + 0.5f);
                s = s > 32767 ? 32767 : s < -32767 ? -32767 : s;
                g_buf[n + 2 * i] = (uint8_t)s; g_buf[n + 2 * i + 1] = (uint8_t)(s >> 8);
            }
            fl_smp_sel(0);
            n += 2 * c; g_off += c;
            if (g_off < len) return n;
            g_stage++; g_off = -1;
            break;
        }
        case 5:
            if (room < 8) return n;
            memcpy(g_buf + n, "END ", 4); W32(g_buf + n + 4, 0);
            n += 8; g_stage = 6;
            break;
        default:
            return n;
        }
    }
}

void pyoko_proj_load_begin(void)
{
    memset(&L, 0, sizeof L);
    L.want = 12; L.frames[0] = L.frames[1] = -1;
}

int pyoko_proj_load_feed(int n)
{
    const uint8_t *p = g_buf;
    if (n > kBuf) n = kBuf;
    while (n > 0 && L.state != 3)
    {
        if (L.state == 0 || L.state == 1)
        {
            while (n > 0 && L.pendN < L.want) { L.pend[L.pendN++] = *p++; --n; }
            if (L.pendN < L.want) break;
            L.pendN = 0;
            if (L.state == 0)
            {
                if (memcmp(L.pend, "PYOKOPRJ", 8) || R32(L.pend + 8) < 1) { L.state = 3; break; }
                fl_reset();	// a project: everything from the engine's defaults, then the file's values
                for (int i = 0; i < kNames; ++i) g_names[i][0] = 0;
                L.reset = true; L.state = 1; L.want = 8;
            }
            else
            {
                memcpy(L.tag, L.pend, 4); L.size = R32(L.pend + 4);
                ChunkStart();
                L.state = L.size ? 2 : 1;
            }
        }
        else
        {
            const uint32_t c = L.size - L.off < (uint32_t)n ? L.size - L.off : (uint32_t)n;
            ChunkByte(p, (int)c);
            p += c; n -= (int)c;
            if (L.off >= L.size) L.state = 1;
        }
    }
    return L.state != 3;
}

int pyoko_proj_load_end(void)
{
    if (!L.reset || L.state == 3) return 0;
    for (int i = 0; i < kNames; ++i) g_names[i][kNameLen - 1] = 0;
    for (int j = 0; j < 2; ++j)
        if (L.frames[j] >= 0)
        {
            fl_smp_sel(j);
            fl_smp_loaded(L.frames[j] < fl_smp_cap() ? L.frames[j] : fl_smp_cap());
            fl_smp_sel(0);
        }
    const int nr = (int)(L.parmN / sizeof(Rec));
    for (int i = 0; i < nr; ++i) Apply(g_rec[i]);
    fl_wave_sel(0); fl_smp_sel(0); fl_drum_sel(0);
    return 1;
}

} // extern "C"
