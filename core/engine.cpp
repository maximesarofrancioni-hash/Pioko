// Pyoko's engine: six tracks, each a generator -> VCF -> AMP sequenced by its Euclidean pattern, Marbles or the
// shift register, on one 16th-note clock and the song's chords (chords.h):
//   1 osc440 (two sst-filters models per voice)   2 the sampler   3 drums (Plaits' models)
//   4 a second sampler   5 a second osc440   6 a mono bass   7 a modal voice (Mutable Instruments Elements)
//   8 Beads, on its input: the mix (in place, before the Vinyl Sim, as the FX it was), one of tracks 1-7 (that track
//     then plays through Beads instead of into the mix) or the platform's external input (fl_in_left / fl_in_right)
// (tracks 2, 3, 4 and 6 through a VCF of two sst-filters models), Tides modulating, Beads and the Vinyl Sim on the
// mix. Tracks 3 to 6 start off: with them off the engine sounds exactly as the two-track one did. Its C API (engine.h) is the WebAssembly exports of the browser build and what the Pi 4
// kernel and the host renderer call. The platform supplies the sampler's memory (pyoko_sample_ram()).
#include "engine.h"
#include "wave_lane.h"
#include "sampler.h"
#include "drums.h"
#include "bass.h"
#include "modal.h"
#include "chords.h"
#include "mods/mods.h"
#include "synth/sst_filter.h"
#include "fx/vinyl.h"
#include "fx/trackfx.h"
#include "stepseq.h"
#include "config/audio_config.h"
#include <cmath>
static constexpr int kBlock = FL_BLOCK;   // frames per fl_render()
// the sequencer clock: 16ths at `bpm`, resolved at block starts; step counts 1..16 after each tick, as
// filter-lab's did (the page and the wave lane read it that way)
// swing: each pair of 16ths lasts two 16ths, the first (1 + swing) of one, the second (1 - swing); 0 = straight,
// 1/3 = triplet
static struct Clock { float bpm = 120.f, swing = 0.f; int step = 0, bar = 0; double toNext = 0.0; } clk;
static Sampler smp, smp2;
// A track's sequencer, VCF (two sst-filters models, as the osc440 voice has) and level: the samplers', the drums',
// the bass's. Each filter is left out while fully open with no resonance (the defaults).
struct SmpTrack
{
    int seq = 0;                       // 0 its Euclidean lane, 1 Marbles (t2 hits, X2 picks the slice), 2 shift register
    synth::SstFilter f[2];
    int model[2] = {17, 5};            // Cytomic SVF LP, Huovilainen 2010 ladder
    float cut[2] = {135.f, 135.f};     // MIDI notes; 135: open
    float res[2] = {0.f, 0.f};
    bool parallel = false;
    float drive = 1.f;
    float envAmt = 0.f, envMs = 200.f; // filter envelope: semitones, decay; restarts on every hit
    float env = 0.f;
    unsigned lastTrig = 0;
    bool on = true;                    // drums, bass: the track plays (the samplers have their own `on`)
    float level = 1.f;                 // drums, bass: linear
};
static SmpTrack trk, trk2, drumTrk, bassTrk;
// back to the defaults in place (a new SmpTrack would take two more filter units from the pool)
static void ResetTrack(SmpTrack &t)
{
    t.seq = 0; t.model[0] = 17; t.model[1] = 5; t.cut[0] = t.cut[1] = 135.f; t.res[0] = t.res[1] = 0.f;
    t.parallel = false; t.drive = 1.f; t.envAmt = 0.f; t.envMs = 200.f; t.env = 0.f; t.lastTrig = 0; t.on = true; t.level = 1.f;
    t.f[0].reset(); t.f[1].reset();
}
static Drums drums, drums2;
static MonoBass bass, bass2;
static SmpTrack drumTrk2, bassTrk2;    // the second drum machine's and bass's VCFs
struct DrumInst { Drums *d; SmpTrack *t; int id; };
struct BassInst { MonoBass *b; SmpTrack *t; int id; };
static const DrumInst kDrumInst[2] = {{&drums, &drumTrk, 3}, {&drums2, &drumTrk2, 9}};
static const BassInst kBassInst[2] = {{&bass, &bassTrk, 6}, {&bass2, &bassTrk2, 10}};
static ModalTrack modal;              // track 7: its own on / level / sequencer; no VCF (Elements has its own)
static int waveSel = 0;                // the instance the fl_wave_* calls address
static float smpInfo[32];
static uint8_t smpOv[256];
static WaveLane wave, wave2;
static unsigned wave2Quiet = 0;       // blocks since track 5 was muted (its tails still render)
static float wbuf[512];
static float waveL[kBlock], waveR[kBlock];   // the wave lane alone, for its spectrum
static int lastStep = -1, lastBar = -1;

static float sampleRate = 44100.f;
static mods::Shift shiftReg;
static mods::MarblesState marbles;
static mods::TidesState tides;
static mods::BeadsState beads;
// Beads: its input (0 the mix, 1-8 that slot, 9 external), its output level (not on the mix: there it
// replaces the mix, as before), its Euclidean lane (seed mode 3: its hits seed grains)
enum { kBeadsMix = 0, kBeadsExt = 9 };
static struct { int src = kBeadsMix; float level = 1.f; int steps = 16, hits = 4, rot = 0; } bdt;
static float inL[kBlock], inR[kBlock];       // the external input, filled by the platform before fl_render
static float srcL[kBlock], srcR[kBlock];     // the track Beads takes, kept out of the mix
static bool BeadsHit(int step)
{
    if (bdt.steps <= 0 || bdt.hits <= 0) return false;
    int i = ((step + bdt.rot) % bdt.steps + bdt.steps) % bdt.steps;
    return (i * bdt.hits) % bdt.steps < bdt.hits;
}
// the SP-303 Vinyl Sim, last; off by default (the page runs its own, in the worklet)
static VinylSim vinyl;
static struct { bool on = false; int comp = 64, noise = 0, wow = 0; double gin = 1, gout = 1; float inDb = 0.f, outDb = 0.f; } vin;
static float modInfo[40];
static unsigned lastNoteOns = 0;
static float applied[16];          // Tides offset applied per destination last block
static float outL[kBlock], outR[kBlock];
// what fl_render_begin leaves for the jobs and fl_render_end: the 16th that started, Beads' lane hit, Tides' sums, the
// slot Beads takes; each instance's block and whether it rendered one
static bool rTick = false, rLane = false;
static float rSum[16];
static int rBeadsSlot = 0;
static float iL[11][kBlock], iR[11][kBlock];
static bool iOn[11];
// the master's input, two blocks of it (one being filled while the other may still be processed), and the output
struct Master { float L[kBlock], R[kBlock], sL[3][kBlock], sR[3][kBlock]; float bpm; };
static Master master[2];
static int k_master = 0;
static float finL[kBlock], finR[kBlock];

// ---- machine instances and the eight track slots (a Tonverk's tracks): each slot plays one instance, through its
// two inserts, its level and pan, into the mix and the two sends. Instances (fl_trk_set's / the page's numbering):
//   1 osc440 A  2 sampler A  3 drums A  4 sampler B  5 osc440 B  6 bass A  7 modal  8 Beads  9 drums B  10 bass B
// An instance no slot holds is not sequenced or rendered (it keeps its settings). By default slot n holds instance n.
enum Machine { kNone, kMOsc, kMSmp, kMDrums, kMBass, kMModal, kMBeads, kMachines };
static const int kInstKind[11] = {kNone, kMOsc, kMSmp, kMDrums, kMSmp, kMOsc, kMBass, kMModal, kMBeads, kMDrums, kMBass};
static const int kNumInst = 10, kNumSlots = 8;
static const double kMidiHold = 1e12;      // a held note's gate, in samples: until its note off
static struct
{
    bool on = true, sync = false, running = true;
    int chanMode = 0, focus = 1;
    uint8_t status = 0, data[2] = {0, 0};
    int nData = 0;
    bool sysex = false;
    int lastNote = -1;
    unsigned count = 0;
    unsigned long pulses = 0, pending = 0;    // clock pulses since Start; 16ths due
    long long blockAt = 0;                    // samples rendered (the clock's time base)
    long long pulseAt[25] = {};               // the last 25 pulses' times: a beat
    int nPulse = 0;
    long long lastPulse = -1000000;
    float bpm = 120.f;
} midi;
// each track's held notes, for the mono machines' last-note priority and for all-notes-off
static struct { int8_t note[16]; float vel[16]; int n = 0; int inst = 0; } midiHeld[kNumSlots + 1];
struct Slot { int inst = 0; float level = 1.f, pan = 0.f, send[3] = {0.f, 0.f, 0.f}; Insert ins[2]; int out = 0; bool mute = false; float mg = 1.f; };
// the buses: a slot's output goes to the master (0) or to bus 1 / 2, which sums its slots, then has its own two
// inserts, level, pan and sends, into the master
enum { kBuses = 2 };
struct Bus { float level = 1.f, pan = 0.f, send[3] = {0.f, 0.f, 0.f}; Insert ins[2]; float L[kBlock], R[kBlock]; bool used = false; };
static Bus buses[kBuses + 1];
// the master compressor, before the limit and the Vinyl Sim (an insert of the compressor type)
static struct { bool on = false; Insert comp; } mst;
static Slot slots[kNumSlots + 1];      // 1..8
static int instSlot[kNumInst + 1];     // the slot holding each instance (0: none)
static void SlotMap() { for (int i = 0; i <= kNumInst; ++i) instSlot[i] = 0; for (int s = 1; s <= kNumSlots; ++s) if (slots[s].inst) instSlot[slots[s].inst] = s; }
static inline bool Live(int inst) { return instSlot[inst] != 0; }
static SendFx sendFx;
// each slot's step sequencer (on: it plays the slot's machine instead of its own lane, Marbles or the register)
static StepSeq seqs[kNumSlots + 1];
static inline bool StepOn(int inst) { return Live(inst) && seqs[instSlot[inst]].on; }
static inline bool Seq(int inst) { return Live(inst) && !seqs[instSlot[inst]].on; }   // its own sequencing plays
static bool beadsStepSeed = false;
// patterns: the eight tracks' steps, four of them (A-D); seqs[] holds the one playing. A pattern picked takes over at
// the next bar; a chain plays its patterns in turn, each for its length in bars (its longest step track's)
enum { kPatterns = 4, kChain = 8 };
static StepPattern patterns[kPatterns][kNumSlots + 1];
static struct { int cur = 0, next = -1, chain[kChain] = {0, -1, -1, -1, -1, -1, -1, -1}, chainLen = 1, chainPos = 0, barsLeft = 0;
                bool chainOn = false; unsigned changes = 0; } pat;
static void LocksRestore(int s);
static void LfoReset();
static void PatternGo(int p)
{
    if (p < 0 || p >= kPatterns) return;
    for (int s = 1; s <= kNumSlots; ++s) { seqs[s].Save(patterns[pat.cur][s]); LocksRestore(s); }
    pat.cur = p;
    for (int s = 1; s <= kNumSlots; ++s) seqs[s].Load(patterns[p][s]);
    pat.next = -1;
    pat.changes++;
}
static int PatternBars()
{
    int b = 1;
    for (int s = 1; s <= kNumSlots; ++s) { int k = seqs[s].Bars(); if (k > b) b = k; }
    return b;
}
static float sendL[3][kBlock], sendR[3][kBlock];

#define API extern "C" __attribute__((used, visibility("default")))   // exported from the WebAssembly build

static void PerfDefaults();
static void PerfSettle();
API void fl_init(float sr)
{
    sampleRate = sr;
    // every setting back to its default (fl_reset: a scene starts from here), the objects kept: the filters keep
    // their units in sst_filter.cpp's pool
    clk = Clock(); wave = WaveLane(); wave2 = WaveLane(); wave.Init(0); wave2.Init(1); lastStep = -1; lastBar = -1;
    for (auto &h : midiHeld) h.n = 0;   // (the MIDI settings are the device's: kept)
    PerfDefaults();
    midi.pending = 0; midi.pulses = 0;
    shiftReg = mods::Shift(); marbles = mods::MarblesState(); tides = mods::TidesState(); beads = mods::BeadsState();
    vin = decltype(vin)(); lastNoteOns = 0; bdt = decltype(bdt)();
    for (int i = 0; i < kBlock; ++i) inL[i] = inR[i] = 0.f;
    for (float &a : applied) a = 0.f;
    smp = Sampler(); smp2 = Sampler();
    wave2.mute = true; wave2Quiet = ~0u; g_progression = 0;
    drums.Init(sr, 0); drums2.Init(sr, 1); bass = MonoBass(); bass.Init(sr); bass2 = MonoBass(); bass2.Init(sr); modal.Init(sr);
    for (int s = 1; s <= kNumSlots; ++s) { Slot &k = slots[s]; k.inst = s; k.level = 1.f; k.pan = 0.f; k.send[0] = k.send[1] = k.send[2] = 0.f; k.out = 0; k.ins[0].SetType(0); k.ins[1].SetType(0); }
    for (Bus &b : buses) { b.level = 1.f; b.pan = 0.f; b.send[0] = b.send[1] = b.send[2] = 0.f; b.ins[0].SetType(0); b.ins[1].SetType(0); b.used = false; }
    mst.on = false; mst.comp.SetType(Insert::kComp); mst.comp.p[0] = 0.3f; mst.comp.p[1] = 0.5f; mst.comp.p[2] = 1.f;
    SlotMap();
    sendFx.Init(sr);
    for (StepSeq &q : seqs) q.Reset();
    StepSeq::fill = false;
    for (auto &P : patterns) for (StepPattern &x : P) x = StepPattern();
    LfoReset();
    pat = decltype(pat)();
    ResetTrack(trk); ResetTrack(trk2); ResetTrack(drumTrk); ResetTrack(bassTrk); ResetTrack(drumTrk2); ResetTrack(bassTrk2);
    drumTrk.on = false; bassTrk.on = false; drumTrk2.on = false; bassTrk2.on = false;
    mods::MarblesInit(sr / kBlock);
    mods::TidesInit();
    mods::BeadsInit(sampleRate);
    vinyl.Init();
    int frames = 0;
    float *ram = pyoko_sample_ram(&frames);
    // the platform's sample memory: half for each sampler
    int half = frames / 2;
    smp.Init(ram, half, sr); smp.MakeDemo();
    smp2.Init(ram + half, frames - half, sr); smp2.MakeKeysDemo(); smp2.on = false;
}

// everything back to its defaults (a scene starts from here)
API void fl_reset() { fl_init(sampleRate); }

// Tides destinations: osc440 parameter id (or -1 for the others) and the range of a full-scale output
struct Dest { int id; float range; };
static const Dest kDest[] = {
    {-1, 0.f},                          // 0 off
    {105, 32.f}, {121, 32.f}, {137, 32.f},   // 1-3 osc 1-3 wave position
    {7, 36.f}, {2, 36.f}, {3, 0.5f},    // 4 filter 2 cutoff, 5 filter 1 cutoff, 6 filter 1 resonance
    {107, 0.45f},                       // 7 osc 1 pulse width
    {8, 0.5f},                          // 8 filter 2 resonance
    {-1, 0.5f}, {-1, 0.5f}, {-1, 12.f}, {-1, 0.5f},    // 9-12 Beads time, size, pitch (semitones), density
};
static const int kNumDest = sizeof(kDest) / sizeof(kDest[0]);
// a track's VCF on its mono buffer (kBlock frames); `trigs` restarts its filter envelope when it changes
static void RunVcf(SmpTrack &t, float *buf, unsigned trigs)
{
    if (trigs != t.lastTrig) { t.lastTrig = trigs; t.env = 1.f; }
    const float envK = std::exp(-(float)kBlock / (t.envMs * 0.001f * sampleRate));
    const int H = (int)audio::kBlockSize;          // the filters ramp over osc440's block
    for (int o = 0; o < kBlock; o += H)
    {
        bool open[2];
        for (int j = 0; j < 2; ++j)
        {
            open[j] = t.cut[j] >= 134.99f && t.res[j] == 0.f && t.envAmt == 0.f;
            t.f[j].set_model(t.model[j]);
            if (!open[j]) t.f[j].set(t.cut[j] + t.envAmt * t.env, t.res[j]);
        }
        float *x = buf + o, y[audio::kBlockSize];
        if (t.parallel)
        {
            for (int i = 0; i < H; ++i) y[i] = x[i] * t.drive;
            if (!open[0]) t.f[0].process_block(x, H);
            if (!open[1]) t.f[1].process_block(y, H);
            for (int i = 0; i < H; ++i) x[i] = 0.5f * (x[i] + y[i]);
        }
        else
        {
            if (!open[0]) t.f[0].process_block(x, H);
            if (!open[1]) { for (int i = 0; i < H; ++i) x[i] *= t.drive; t.f[1].process_block(x, H); }
        }
    }
    t.env *= envK;
}

// ---- the step sequencers' trigs on the machines, and their parameter locks
// Lock codes: 0-99 the slot's (fl_slot_set: 2 level, 3 pan, 4 / 5 sends, 11-13 / 21-23 the inserts' controls),
// 1000 + id an osc440 parameter, 2000 + key fl_trk_set's (VCF 10-19, bass 20-32, modal 40-60), 3000 + key the
// sampler's (fl_smp_set), 4000 + voice * 20 + key a drum voice's, 5000 + key Beads' (fl_mod_set 3).
API void fl_slot_set(int s, int key, float v);
API float fl_slot_get(int s, int key);
API void fl_trk_set(int t, int key, float v);
API float fl_trk_get(int t, int key);
API void fl_smp_set(int key, float v);
API float fl_smp_get(int key);
API void fl_drum_set(int voice, int key, float v);
API float fl_drum_get(int voice, int key);
API void fl_mod_set(int group, int key, float v);
API float fl_mod_get(int group, int key);
static int smpSel = 0, drumSel = 0;    // the sampler / drum machine the fl_smp_* / fl_drum_* calls address
static float LockGet(int inst, int code)
{
    const int s = instSlot[inst];
    if (code < 1000) return fl_slot_get(s, code);
    if (code < 2000) return (inst == 5 ? wave2 : wave).Param((uint16_t)(code - 1000));
    if (code < 3000) return fl_trk_get(inst, code - 2000);
    if (code < 4000) { int o = smpSel; smpSel = inst == 4; float v = fl_smp_get(code - 3000); smpSel = o; return v; }
    if (code < 5000) { int o = drumSel; drumSel = inst == 9; float v = fl_drum_get((code - 4000) / 20, (code - 4000) % 20); drumSel = o; return v; }
    return fl_mod_get(3, code - 5000);
}
static void LockSet(int inst, int code, float v)
{
    const int s = instSlot[inst];
    if (code < 1000) fl_slot_set(s, code, v);
    else if (code < 2000) (inst == 5 ? wave2 : wave).SetParam((uint16_t)(code - 1000), v);
    else if (code < 3000) fl_trk_set(inst, code - 2000, v);
    else if (code < 4000) { int o = smpSel; smpSel = inst == 4; fl_smp_set(code - 3000, v); smpSel = o; }
    else if (code < 5000) { int o = drumSel; drumSel = inst == 9; fl_drum_set((code - 4000) / 20, (code - 4000) % 20, v); drumSel = o; }
    else fl_mod_set(3, code - 5000, v);
}
// each slot's locks in force (until its next trig): the parameter and the value it had
static struct { int inst = 0, code[4] = {-1, -1, -1, -1}; float base[4] = {}; } held[kNumSlots + 1];
static void LocksRestore(int s)
{
    for (int k = 0; k < 4; ++k)
        if (held[s].code[k] >= 0 && Live(held[s].inst)) LockSet(held[s].inst, held[s].code[k], held[s].base[k]);
    for (int &c : held[s].code) c = -1;
}
// ---- per-track LFOs: two per slot, on any lockable parameter (the lock codes), around a base that follows the
// parameter: when its knob or a lock moves it, that is the new centre.
// A lock code's range (the LFO's depth is a share of it)
static void CodeRange(int c, float &lo, float &hi)
{
    lo = 0.f; hi = 1.f;
    if (c < 1000) { if (c == 2) hi = 1.5f; else if (c == 3) lo = -1.f; return; }
    if (c < 2000)
    {
        const int id = c - 1000;
        if (id == 2 || id == 7) { lo = 20.f; hi = 135.f; } else if (id == 6 || id == 11) { lo = -48.f; hi = 72.f; }
        else if (id == 9) { lo = 1.f; hi = 4.f; } else if (id >= 100 && (id - 100) % 16 == 5) { hi = 63.f; }
        return;
    }
    if (c < 3000)
    {
        const int k = c - 2000;
        if (k == 12 || k == 13) { lo = 20.f; hi = 135.f; } else if (k == 17) { lo = 1.f; hi = 4.f; } else if (k == 18) { lo = -48.f; hi = 72.f; }
        else if (k == 19 || k == 24) { lo = 10.f; hi = 3000.f; } else if (k == 22) { hi = 500.f; } else if (k == 23) { lo = 0.5f; hi = 500.f; }
        else if (k == 26) { lo = 5.f; hi = 2000.f; }
        return;
    }
    if (c < 4000)
    {
        const int k = c - 3000;
        if (k == 2) { lo = -24.f; hi = 24.f; } else if (k == 4) { lo = 0.5f; hi = 500.f; } else if (k == 5) { hi = 3000.f; }
        else if (k == 14) { lo = -100.f; hi = 100.f; }
        return;
    }
    if (c < 5000) { if ((c - 4000) % 20 == 1) { lo = 20.f; hi = 90.f; } return; }
    if (c - 5000 == 4) { lo = -24.f; hi = 24.f; }
}
struct Lfo
{
    int dest = -1;          // a lock code; -1 off
    int shape = 0;          // 0 sine, 1 triangle, 2 saw up, 3 saw down, 4 square, 5 sample & hold, 6 smooth random
    bool sync = true;       // the rate: synced (an index of kSync) or free (Hz)
    float rate = 7.f;       // sync: 7 = a bar
    float depth = 0.f;      // -1..1, of the parameter's range
    bool retrig = false;    // its phase back to `phase` on each of the track's trigs
    float phase = 0.f;      // 0..1
    double ph = 0.0;
    float rnd[2] = {0.f, 0.f};
    float out = 0.f;        // -1..1, now
};
static const float kSync[10] = {1.f, 2.f, 3.f, 4.f, 6.f, 8.f, 12.f, 16.f, 32.f, 64.f};   // 16ths a cycle
static Lfo lfos[kNumSlots + 1][2];
static struct LfoHeld { int code = -1; float base = 0.f, last = 0.f; } lfoHeld[kNumSlots + 1][2];
static unsigned lfoTrigs[kNumSlots + 1];
static uint32_t lfoRng = 0x9e3779b9u;
static unsigned TrigCount(int inst)
{
    switch (kInstKind[inst])
    {
    case kMOsc: return (inst == 5 ? wave2 : wave).noteOns;
    case kMSmp: return (inst == 4 ? smp2 : smp).Triggers();
    case kMDrums: return kDrumInst[inst == 9].d->AllTriggers();
    case kMBass: return kBassInst[inst == 10].b->Triggers();
    case kMModal: return modal.Triggers();
    }
    return 0;
}
static void LfoReset()
{
    for (int s = 0; s <= kNumSlots; ++s) for (int k = 0; k < 2; ++k) { lfos[s][k] = Lfo(); lfoHeld[s][k] = LfoHeld(); }
    for (unsigned &t : lfoTrigs) t = 0;
    lfoRng = 0x9e3779b9u;
}
static void LfoRelease(int s, int k)
{
    LfoHeld &h = lfoHeld[s][k];
    if (h.code >= 0 && slots[s].inst) LockSet(slots[s].inst, h.code, h.base);
    h.code = -1;
}
static void LfoStep(int s)
{
    const int inst = slots[s].inst;
    if (!inst) return;
    const unsigned trigs = TrigCount(inst);
    const bool trig = trigs != lfoTrigs[s];
    lfoTrigs[s] = trigs;
    const double sp16 = sampleRate * 60.0 / clk.bpm / 4.0;
    for (int k = 0; k < 2; ++k)
    {
        Lfo &L = lfos[s][k];
        if (L.dest < 0 && lfoHeld[s][k].code < 0) { L.out = 0.f; continue; }
        if (trig && L.retrig) L.ph = L.phase;
        const double inc = L.sync ? kBlock / (sp16 * kSync[(int)L.rate < 0 ? 0 : (int)L.rate > 9 ? 9 : (int)L.rate])
                                  : kBlock * (double)L.rate / sampleRate;
        L.ph += inc;
        bool wrap = false;
        while (L.ph >= 1.0) { L.ph -= 1.0; wrap = true; }
        if (wrap || (trig && L.retrig)) { L.rnd[0] = L.rnd[1]; lfoRng = lfoRng * 1664525u + 1013904223u; L.rnd[1] = (float)(lfoRng >> 8) / 8388608.f - 1.f; }
        const float x = (float)L.ph;
        switch (L.shape)
        {
        case 0: L.out = std::sin(6.2831853f * x); break;
        case 1: L.out = x < 0.25f ? 4.f * x : x < 0.75f ? 2.f - 4.f * x : 4.f * x - 4.f; break;
        case 2: L.out = 2.f * x - 1.f; break;
        case 3: L.out = 1.f - 2.f * x; break;
        case 4: L.out = x < 0.5f ? 1.f : -1.f; break;
        case 5: L.out = L.rnd[1]; break;
        default: { float t = 0.5f - 0.5f * std::cos(3.14159265f * x); L.out = L.rnd[0] + (L.rnd[1] - L.rnd[0]) * t; break; }
        }
    }
    // each parameter modulated: its base (moved when something else moves it) plus both LFOs' offsets on it
    for (int k = 0; k < 2; ++k)
    {
        LfoHeld &h = lfoHeld[s][k];
        const int want = lfos[s][k].dest;
        if (h.code >= 0 && h.code != want) LfoRelease(s, k);
        if (want < 0) continue;
        if (k == 1 && lfos[s][0].dest == want) { if (h.code >= 0) LfoRelease(s, 1); continue; }   // LFO 1 carries both
        float lo, hi;
        CodeRange(want, lo, hi);
        const float cur = LockGet(inst, want);
        if (h.code != want || cur != h.last) h.base = cur;
        h.code = want;
        float off = lfos[s][k].out * lfos[s][k].depth;
        if (k == 0 && lfos[s][1].dest == want) off += lfos[s][1].out * lfos[s][1].depth;
        float v = h.base + off * 0.5f * (hi - lo);
        v = v < lo ? lo : v > hi ? hi : v;
        LockSet(inst, want, v);
        h.last = LockGet(inst, want);
    }
}

static void StepFire(int s, int i, int rt, float vel)
{
    StepSeq &q = seqs[s];
    const StepTrig &T = q.s[i];
    const int inst = slots[s].inst;
    const double sp16 = sampleRate * 60.0 / clk.bpm / 4.0;
    if (rt == 0)
    {
        if (!q.Pass(i)) return;
        LocksRestore(s);
        held[s].inst = inst;
        for (int k = 0; k < 4; ++k)
            if (T.lock[k] >= 0) { held[s].code[k] = T.lock[k]; held[s].base[k] = LockGet(inst, T.lock[k]); LockSet(inst, T.lock[k], T.lockV[k]); }
        if (T.retrig) q.Retrigs(i, sp16);
    }
    const int step = (clk.step + 15) % 16, bar = clk.bar;
    switch (kInstKind[inst])
    {
    case kMOsc: { WaveLane &w = inst == 5 ? wave2 : wave; if (!w.mute) w.Play(bar, vel, w.gate * T.len * sp16, T.note); break; }
    case kMSmp: (inst == 4 ? smp2 : smp).Fire(step, bar, sp16, T.note, vel, T.len); break;
    case kMDrums:
    {
        const DrumInst &D = kDrumInst[inst == 9];
        if (!D.t->on) break;
        const int mask = T.note ? T.note : 1;
        for (int v = 0; v < Drums::kVoices; ++v) if ((mask >> v & 1) && D.d->v[v].on) D.d->Trigger(v, vel);
        break;
    }
    case kMBass: { const BassInst &B = kBassInst[inst == 10]; if (B.t->on) B.b->Play(step, bar, sp16, vel, T.note, T.len); break; }
    case kMModal: if (modal.on) modal.Play(step, bar, sp16, vel, T.note, T.len); break;
    case kMBeads: beadsStepSeed = true; break;
    }
}

// ---- MIDI in: a byte stream (fl_midi_byte), from the Pi's USB MIDI or the page's Web MIDI. Notes play a track's
// machine and hold until their note off; CCs move its controls (as a knob does: an LFO on one follows it); program
// changes 0-3 pick patterns A-D; MIDI clock can drive the song's 16ths (6 pulses each), Start / Stop / Continue and
// song position with it.
//   fl_midi_set (key, v): 0 on, 1 follow MIDI clock, 2 channels (0 any channel plays the track being edited, 1 channel n
//   plays track n), 4 the track being edited (the platform keeps it current), 5 all held notes off. fl_midi_get: the same, and 5 the last
//   note (-1 none), 6 messages so far, 7 the clock running, 8 the clock's tempo, 9 1 while clock pulses arrive.
//   CCs: 1 LFO 1 depth, 7 level, 10 pan, 71 resonance, 74 cutoff (the modal voice: damping, brightness), 91 / 92 / 93
//   sends A / B / C, 120 / 123 all notes off. The drums: GM notes (36 kick, 38 / 40 snare, 42 / 44 closed hat, 46 open
//   hat). The sampler: Keys mode plays the note, else note 36 (C2) is its first slice, upward.
static int MidiSlot(int ch)
{
    if (midi.chanMode == 0) return midi.focus >= 1 && midi.focus <= kNumSlots ? midi.focus : 0;
    return ch + 1 <= kNumSlots ? ch + 1 : 0;
}
// the codes any machine has: its cutoff, its resonance (the modal voice: brightness, damping; Beads: none)
enum { kCutoffAny = 9000, kResAny = 9001 };
static int AnyCode(int kind, int code)
{
    if (code == kCutoffAny) return kind == kMOsc ? 1002 : kind == kMModal ? 2051 : kind == kMSmp || kind == kMDrums || kind == kMBass ? 2012 : -1;
    if (code == kResAny) return kind == kMOsc ? 1003 : kind == kMModal ? 2052 : kind == kMSmp || kind == kMDrums || kind == kMBass ? 2014 : -1;
    return code;
}
static void MidiPlay(int s, int note, float vel)
{
    const int inst = slots[s].inst;
    switch (kInstKind[inst])
    {
    case kMOsc: { WaveLane &w = inst == 5 ? wave2 : wave; if (!w.mute) w.ExternalNote(note, vel, kMidiHold); break; }
    case kMSmp:
    {
        Sampler &q = inst == 4 ? smp2 : smp;
        if (!q.on) break;
        if (q.mode == 2) { q.Note(note, vel, kMidiHold); break; }
        const int n = q.NumSlices();
        q.trigVel = vel;
        q.Trigger(q.mode == 0 ? -1 : ((note - 36) % n + n) % n);
        q.trigVel = 1.f;
        break;
    }
    case kMDrums:
    {
        const DrumInst &D = kDrumInst[inst == 9];
        const int v = note == 35 || note == 36 ? 0 : note == 38 || note == 40 || note == 37 || note == 39 ? 1 : note == 42 || note == 44 ? 2 : note == 46 ? 3 : -1;
        if (D.t->on && v >= 0 && D.d->v[v].on) D.d->Trigger(v, vel);
        break;
    }
    case kMBass: { const BassInst &B = kBassInst[inst == 10]; if (B.t->on) B.b->Note(note, vel, kMidiHold); break; }
    case kMModal: if (modal.on) modal.Note(note, vel, kMidiHold); break;
    case kMBeads: beadsStepSeed = true; break;
    }
}
static void MidiNoteOn(int s, int note, float vel)
{
    auto &h = midiHeld[s];
    if (h.inst != slots[s].inst) h.n = 0;
    h.inst = slots[s].inst;
    for (int i = 0; i < h.n; ++i) if (h.note[i] == note) { for (int j = i; j < h.n - 1; ++j) { h.note[j] = h.note[j + 1]; h.vel[j] = h.vel[j + 1]; } h.n--; break; }
    if (h.n == 16) { for (int j = 0; j < 15; ++j) { h.note[j] = h.note[j + 1]; h.vel[j] = h.vel[j + 1]; } h.n--; }
    h.note[h.n] = (int8_t)note; h.vel[h.n] = vel; h.n++;
    midi.lastNote = note;
    MidiPlay(s, note, vel);
}
static void MidiNoteOff(int s, int note)
{
    auto &h = midiHeld[s];
    int i = 0;
    while (i < h.n && h.note[i] != note) ++i;
    if (i == h.n) return;
    const bool last = i == h.n - 1;
    for (int j = i; j < h.n - 1; ++j) { h.note[j] = h.note[j + 1]; h.vel[j] = h.vel[j + 1]; }
    h.n--;
    const int inst = slots[s].inst;
    if (inst != h.inst) return;
    switch (kInstKind[inst])
    {
    case kMOsc: (inst == 5 ? wave2 : wave).ExternalRelease(note); break;
    case kMSmp: (inst == 4 ? smp2 : smp).Release(note); break;
    case kMBass: case kMModal:              // mono: back to the last key still held (legato), else the release
    {
        if (!last) break;
        MonoBass *b = kInstKind[inst] == kMBass ? kBassInst[inst == 10].b : nullptr;
        if (h.n > 0) MidiPlay(s, h.note[h.n - 1], h.vel[h.n - 1]);
        else if (b) b->Release();
        else modal.Release();
        break;
    }
    }
}
static void MidiAllOff(int s)
{
    while (midiHeld[s].n > 0) MidiNoteOff(s, midiHeld[s].note[midiHeld[s].n - 1]);
}
static void MidiCC(int s, int cc, int val)
{
    const int inst = slots[s].inst;
    if (!inst) return;
    if (cc == 120 || cc == 123) { MidiAllOff(s); return; }
    if (cc == 1) { lfos[s][0].depth = val / 127.f; return; }
    const int k = kInstKind[inst];
    int code = -1;
    switch (cc)
    {
    case 7: code = 2; break; case 10: code = 3; break;
    case 91: code = 4; break; case 92: code = 5; break; case 93: code = 7; break;
    case 74: code = AnyCode(k, kCutoffAny); break;
    case 71: code = AnyCode(k, kResAny); break;
    }
    if (code < 0) return;
    float lo, hi;
    CodeRange(code, lo, hi);
    if (code == 2) hi = 1.f;                // level: 127 is unity
    LockSet(inst, code, lo + (hi - lo) * val / 127.f);
}
static void MidiStart(bool fromTop)
{
    if (fromTop) { clk.step = 0; clk.bar = 0; lastStep = -1; }
    midi.pulses = 0; midi.pending = 0; midi.running = true;
}
static void MidiMessage(uint8_t st, uint8_t d1, uint8_t d2)
{
    midi.count++;
    const int type = st & 0xf0, s = MidiSlot(st & 0x0f);
    switch (type)
    {
    case 0x90: if (s) { if (d2) MidiNoteOn(s, d1, d2 / 127.f); else MidiNoteOff(s, d1); } break;
    case 0x80: if (s) MidiNoteOff(s, d1); break;
    case 0xb0: if (s) MidiCC(s, d1, d2); break;
    case 0xc0: if (d1 < kPatterns) fl_pat_set(0, (float)d1); break;
    case 0xf0:
        if (st == 0xf2 && midi.sync)          // song position: 16ths from the start
        {
            const int spp = d1 | d2 << 7;
            clk.bar = spp / 16; clk.step = spp % 16; lastStep = -1;
            midi.pulses = 0; midi.pending = 0;
        }
        break;
    }
}
static void MidiRealtime(uint8_t b)
{
    switch (b)
    {
    case 0xf8:                              // a clock pulse: 24 a beat
    {
        const long long now = midi.blockAt;
        midi.lastPulse = now;
        for (int i = 24; i > 0; --i) midi.pulseAt[i] = midi.pulseAt[i - 1];
        midi.pulseAt[0] = now;
        if (midi.nPulse < 25) midi.nPulse++;
        if (midi.nPulse == 25 && now > midi.pulseAt[24])
        {
            float b = (float)(60.0 * sampleRate / (double)(now - midi.pulseAt[24]));
            if (b >= 20.f && b <= 400.f) midi.bpm += (b - midi.bpm) * (fabsf(b - midi.bpm) > 3.f ? 1.f : 0.25f);
        }
        if (midi.sync && midi.running)
        {
            if (midi.pulses % 6 == 0) midi.pending++;
            midi.pulses++;
            clk.bpm = midi.bpm;
        }
        break;
    }
    case 0xfa: if (midi.sync) MidiStart(true); break;     // Start
    case 0xfb: if (midi.sync) midi.running = true; break; // Continue
    case 0xfc: if (midi.sync) { midi.running = false; for (int s = 1; s <= kNumSlots; ++s) MidiAllOff(s); } break;   // Stop
    }
}
API void fl_midi_byte(int byte)
{
    const uint8_t b = (uint8_t)byte;
    if (!midi.on) return;
    if (b >= 0xf8) { MidiRealtime(b); return; }          // anywhere, even inside another message
    if (b == 0xf0) { midi.sysex = true; return; }
    if (b == 0xf7) { midi.sysex = false; return; }
    if (b & 0x80)
    {
        midi.sysex = false;
        midi.status = b; midi.nData = 0;
        if (b == 0xf6) { midi.status = 0; }             // tune request: nothing
        return;
    }
    if (midi.sysex || !midi.status) return;
    midi.data[midi.nData++] = b;
    const int type = midi.status & 0xf0;
    const int need = type == 0xc0 || type == 0xd0 || midi.status == 0xf3 || midi.status == 0xf1 ? 1 : 2;
    if (midi.nData < need) return;
    MidiMessage(midi.status, midi.data[0], need > 1 ? midi.data[1] : 0);
    midi.nData = 0;
    if (midi.status >= 0xf0) midi.status = 0;            // system common: no running status
}
API void fl_midi_set(int key, float v)
{
    switch (key)
    {
    case 0: midi.on = v > 0.5f; if (!midi.on) for (int s = 1; s <= kNumSlots; ++s) MidiAllOff(s); break;
    case 1: midi.sync = v > 0.5f; midi.running = true; midi.pending = 0; midi.pulses = 0; break;
    case 2: { const int m = v > 0.5f ? 1 : 0; if (m != midi.chanMode) for (int s = 1; s <= kNumSlots; ++s) MidiAllOff(s); midi.chanMode = m; break; }
    case 5: for (int s = 1; s <= kNumSlots; ++s) MidiAllOff(s); break;   // panic: every held note off
    case 4: { const int f = (int)v; if (f != midi.focus && midi.chanMode == 0 && midi.focus >= 1 && midi.focus <= kNumSlots) MidiAllOff(midi.focus); midi.focus = f; break; }
    }
}
API float fl_midi_get(int key)
{
    switch (key)
    {
    case 0: return midi.on; case 1: return midi.sync; case 2: return (float)midi.chanMode; case 4: return (float)midi.focus;
    case 5: return (float)midi.lastNote; case 6: return (float)midi.count; case 7: return midi.running;
    case 8: return midi.bpm; case 9: return midi.blockAt - midi.lastPulse < (long long)(sampleRate / 2) ? 1.f : 0.f;
    }
    return 0.f;
}

// ---- performance: a fader between two scenes, as on an Octatrack. Each scene holds controls (a track, a lock code or
// 9000 / 9001 its cutoff / resonance on any machine, a value 0..1 of the control's range); the fader sets each control
// between its scene A and scene B values, a scene without it standing for where the control is (its base, which
// follows the knob and the step locks, as an LFO's does). Fader at A with scene A empty: nothing runs.
//   fl_perf_set (scene, i, field, v): scene 0 A / 1 B, entry i 0..23, field 0 track (0: empty), 1 code, 2 value;
//   scene -1: field 0 the fader (0 A .. 1 B). fl_perf_get: the same.
enum { kPerfMax = 24 };
struct PerfEntry { int slot = 0, code = -1; float u = 0.f; };
static struct { float x = 0.f; PerfEntry e[2][kPerfMax]; } perf;
static struct PerfHeld { int slot = 0, inst = 0, code = -1; float base = 0.f, last = 0.f; bool on = false, used = false; } perfHeld[2 * kPerfMax];
static void PerfDefaults()
{
    perf = {};
    for (int s = 1; s <= kNumSlots; ++s)             // scene B: every track's filter down, its reverb send up
    {
        perf.e[1][2 * (s - 1)] = {s, kCutoffAny, 0.3f};
        perf.e[1][2 * (s - 1) + 1] = {s, 4, 0.7f};
    }
    for (PerfHeld &h : perfHeld) h = PerfHeld();
}
static void PerfRelease(PerfHeld &h)
{
    if (h.on && h.inst && slots[h.slot].inst == h.inst)
    {
        bool lfo = false;
        for (int k = 0; k < 2; ++k) if (lfoHeld[h.slot][k].code == h.code) { lfoHeld[h.slot][k].base = h.base; lfo = true; }
        if (!lfo) LockSet(h.inst, h.code, h.base);
    }
    h = PerfHeld();
}
static void PerfSettle() { for (PerfHeld &h : perfHeld) if (h.on) PerfRelease(h); }
static void PerfStep()
{
    bool anyA = false;
    for (const PerfEntry &e : perf.e[0]) anyA = anyA || e.slot;
    for (PerfHeld &h : perfHeld) h.used = false;
    if (perf.x > 0.f || anyA)
        for (int sc = 0; sc < 2; ++sc)
            for (const PerfEntry &e : perf.e[sc])
            {
                if (e.slot < 1 || e.slot > kNumSlots || !slots[e.slot].inst) continue;
                const int inst = slots[e.slot].inst, code = AnyCode(kInstKind[inst], e.code);
                if (code < 0) continue;
                PerfHeld *h = nullptr;
                for (PerfHeld &x : perfHeld) if (x.on && x.slot == e.slot && x.code == code && x.inst == inst) { h = &x; break; }
                if (h && h->used) continue;          // (done this block: both scenes hold it)
                if (!h) { for (PerfHeld &x : perfHeld) if (!x.on) { h = &x; break; } if (!h) continue; }
                // its values in A and B (a scene without it: the base)
                float ua = -1.f, ub = -1.f;
                for (const PerfEntry &f : perf.e[0]) if (f.slot == e.slot && AnyCode(kInstKind[inst], f.code) == code) ua = f.u;
                for (const PerfEntry &f : perf.e[1]) if (f.slot == e.slot && AnyCode(kInstKind[inst], f.code) == code) ub = f.u;
                float lo, hi;
                CodeRange(code, lo, hi);
                LfoHeld *lh = nullptr;
                for (int k = 0; k < 2; ++k) if (lfoHeld[e.slot][k].code == code) lh = &lfoHeld[e.slot][k];
                const float cur = lh ? lh->base : LockGet(inst, code);
                if (!h->on || (!lh && cur != h->last)) h->base = cur;
                const float a = ua >= 0.f ? lo + (hi - lo) * ua : h->base, b = ub >= 0.f ? lo + (hi - lo) * ub : h->base;
                const float v = a + (b - a) * perf.x;
                if (lh) lh->base = v;                // an LFO on it swings around the fader's value
                else { LockSet(inst, code, v); h->last = LockGet(inst, code); }
                h->slot = e.slot; h->inst = inst; h->code = code; h->on = true; h->used = true;
            }
    for (PerfHeld &h : perfHeld) if (h.on && !h.used) PerfRelease(h);
}
API void fl_perf_set(int sc, int i, int field, float v)
{
    if (sc == -1) { if (field == 0) perf.x = v < 0.f ? 0.f : v > 1.f ? 1.f : v; return; }
    if (sc < 0 || sc > 1 || i < 0 || i >= kPerfMax) return;
    PerfEntry &e = perf.e[sc][i];
    if (field == 0) e.slot = v < 1.f || v > kNumSlots ? 0 : (int)v;
    else if (field == 1) e.code = (int)v;
    else if (field == 2) e.u = v < 0.f ? 0.f : v > 1.f ? 1.f : v;
}
API float fl_perf_get(int sc, int i, int field)
{
    if (sc == -1) return field == 0 ? perf.x : 0.f;
    if (sc < 0 || sc > 1 || i < 0 || i >= kPerfMax) return 0.f;
    const PerfEntry &e = perf.e[sc][i];
    return field == 0 ? (float)e.slot : field == 1 ? (float)e.code : field == 2 ? e.u : 0.f;
}

API void fl_render_begin()
{
    for (int i = 0; i < kBlock; ++i) outL[i] = outR[i] = 0.f;
    midi.blockAt += kBlock;
    bool advance = false;
    if (midi.sync)                          // MIDI clock: a 16th each 6 pulses (its swing is the clock's own)
    {
        if (midi.pending > 0) { midi.pending--; advance = true; }
        clk.toNext = 0.0;
    }
    else
    {
        clk.toNext -= kBlock;
        advance = clk.toNext <= 0.0;
    }
    if (advance)
    {
        if (clk.step >= 16) { clk.step = 0; ++clk.bar; }
        ++clk.step;
        if (!midi.sync) clk.toNext += sampleRate * 60.0 / clk.bpm / 4.0 * (clk.step & 1 ? 1.0 + clk.swing : 1.0 - clk.swing);
    }
    rTick = false; rLane = false;
    // each new 16th triggers the wave lane and the sampler
    int st = clk.step, bar = clk.bar;
    if (st != lastStep || bar != lastBar)
    {
        lastStep = st; lastBar = bar;
        double sp16 = sampleRate * 60.0 / clk.bpm / 4.0;
        int step = (st + 15) % 16;
        if (Seq(1)) wave.Tick(step, bar, sp16);
        smp.external = trk.seq != 0 || StepOn(2);
        if (Live(2)) smp.Tick(step, bar, sp16);   // (its recording arms on the downbeat)
        // the new tracks, on their own lanes
        if (!wave2.mute && Seq(5)) wave2.Tick(step, bar, sp16);
        smp2.external = trk2.seq != 0 || StepOn(4);
        if (Live(4)) smp2.Tick(step, bar, sp16);
        for (const DrumInst &D : kDrumInst) if (Seq(D.id) && D.t->on && D.t->seq == 0) D.d->Tick(step);
        for (const BassInst &B : kBassInst) if (Seq(B.id) && B.t->on && B.t->seq == 0) B.b->Tick(step, bar, sp16);
        if (Seq(7) && modal.on && modal.seq == 0) modal.Tick(step, bar, sp16);
        bool shiftNew = (!wave2.mute && Seq(5) && wave2.mode == WaveLane::kShift) || (smp2.on && Seq(4) && trk2.seq == 2) ||
                        (Seq(7) && modal.on && modal.seq == 2);
        for (const DrumInst &D : kDrumInst) shiftNew = shiftNew || (Seq(D.id) && D.t->on && D.t->seq == 2);
        for (const BassInst &B : kBassInst) shiftNew = shiftNew || (Seq(B.id) && B.t->on && B.t->seq == 2);
        if ((Seq(1) && wave.mode == WaveLane::kShift) || (Seq(2) && trk.seq == 2) || shiftNew)
        {
            // the register advances on every 16th (once, whichever tracks it plays); the gate mode decides which
            // steps play: each track's Euclidean hits, bit 0, or every 16th
            bool bit0 = false;
            int n = shiftReg.Step(bit0);
            if (Seq(1) && wave.mode == WaveLane::kShift && (shiftReg.gateMode == 0 ? wave.Hit(step) : (shiftReg.gateMode == 1 ? bit0 : true)))
                wave.ExternalNote(45 + 12 * wave.octave + n - 12, step % 4 == 0 ? 0.95f : 0.8f, wave.gate * sp16);
            if (Seq(2) && trk.seq == 2 && smp.on && (shiftReg.gateMode == 0 ? smp.Hit(step) : (shiftReg.gateMode == 1 ? bit0 : true)))
                smp.Trigger((shiftReg.reg & 0xff) * smp.NumSlices() / 256);   // the register's low byte picks the slice
            if (shiftNew)
            {
                auto gate = [&](bool hit) { return shiftReg.gateMode == 0 ? hit : (shiftReg.gateMode == 1 ? bit0 : true); };
                if (!wave2.mute && Seq(5) && wave2.mode == WaveLane::kShift && gate(wave2.Hit(step)))
                    wave2.ExternalNote(45 + 12 * wave2.octave + n - 12, step % 4 == 0 ? 0.95f : 0.8f, wave2.gate * sp16);
                if (Seq(4) && smp2.on && trk2.seq == 2 && gate(smp2.Hit(step)))
                    smp2.Trigger(((shiftReg.reg >> 8) & 0xff) * smp2.NumSlices() / 256);   // the next byte for this one
                for (const DrumInst &D : kDrumInst)
                    if (Seq(D.id) && D.t->on && D.t->seq == 2)     // the register's bits: kick bit 0, snare 3, hats 1 and 6
                    {
                        static const int kBit[Drums::kVoices] = {0, 3, 1, 6};
                        for (int v = 0; v < Drums::kVoices; ++v)
                            if (D.d->v[v].on && (shiftReg.reg >> kBit[v] & 1) && (shiftReg.gateMode != 0 || D.d->Hit(v, step)))
                                D.d->Trigger(v, step % 4 == 0 ? 0.9f : 0.6f);
                    }
                for (const BassInst &B : kBassInst)
                    if (Seq(B.id) && B.t->on && B.t->seq == 2 && gate(B.b->Hit(step)))
                        B.b->Note(33 + 12 * B.b->octave + n, step % 4 == 0 ? 1.f : 0.8f, B.b->gate * sp16);
                if (Seq(7) && modal.on && modal.seq == 2 && gate(modal.Hit(step)))
                    modal.Note(57 + 12 * modal.octave + n - 12, step % 4 == 0 ? 0.9f : 0.7f, modal.gate * sp16);
            }
        }
        rLane = Seq(8) && BeadsHit(step);
        // a bar starts: the pattern picked, or the chain's next when the one playing has lasted its bars
        if (step == 0)
        {
            if (pat.chainOn && pat.chainLen > 1 && pat.next < 0 && --pat.barsLeft <= 0)
            {
                pat.chainPos = (pat.chainPos + 1) % pat.chainLen;
                if (pat.chain[pat.chainPos] != pat.cur) pat.next = pat.chain[pat.chainPos];
                else pat.barsLeft = PatternBars();
            }
            if (pat.next >= 0) { PatternGo(pat.next); pat.barsLeft = PatternBars(); }
        }
        // the step sequencers: the trigs due in this 16th
        for (int s = 1; s <= kNumSlots; ++s)
            if (seqs[s].on && slots[s].inst) seqs[s].Tick((long)bar * 16 + step, sp16);
        rTick = true;
    }
    // Marbles, every block, clocked by the 16ths
    mods::MarblesStep(marbles, rTick);
    if (Seq(1) && wave.mode == WaveLane::kMarbles)
    {
        double sp16 = sampleRate * 60.0 / clk.bpm / 4.0;
        for (int c = 0; c < 3; c += 2)          // t1 plays X1, t3 plays X3
            if (marbles.rise[c])
                wave.ExternalNote(45 + 12 * wave.octave + (int)std::lround(marbles.x[c] * 12.f), c ? 0.75f : 0.9f, wave.gate * sp16);
    }
    // X in 0..1 of its range
    auto unitX = [](int c) {
        static const float kLo[3] = {0.f, 0.f, -5.f}, kHi[3] = {2.f, 5.f, 5.f};   // the X range, volts
        int r = marbles.range < 0 ? 0 : (marbles.range > 2 ? 2 : marbles.range);
        float u = (marbles.x[c] - kLo[r]) / (kHi[r] - kLo[r]);
        return u < 0.f ? 0.f : (u > 0.999f ? 0.999f : u);
    };
    if (Seq(2) && trk.seq == 1 && smp.on && marbles.rise[1])          // t2 plays the sampler, X2 picks the slice
        smp.Trigger((int)(unitX(1) * smp.NumSlices()));
    // the new tracks: osc440 2 on t3 / X3, sampler 2 on t3 (X3 the slice), the bass on t1 / X1, the drums on all three
    {
        double sp16 = sampleRate * 60.0 / clk.bpm / 4.0;
        if (!wave2.mute && Seq(5) && wave2.mode == WaveLane::kMarbles && marbles.rise[2])
            wave2.ExternalNote(45 + 12 * wave2.octave + (int)std::lround(marbles.x[2] * 12.f), 0.8f, wave2.gate * sp16);
        if (Seq(4) && trk2.seq == 1 && smp2.on && marbles.rise[2])
            smp2.Trigger((int)(unitX(2) * smp2.NumSlices()));
        for (const BassInst &B : kBassInst)
            if (Seq(B.id) && B.t->on && B.t->seq == 1 && marbles.rise[0])
                B.b->Note(33 + 12 * B.b->octave + (int)std::lround(marbles.x[0] * 12.f), 0.9f, B.b->gate * sp16);
        if (Seq(7) && modal.on && modal.seq == 1 && marbles.rise[1])     // the modal voice on t2 / X2
            modal.Note(57 + 12 * modal.octave + (int)std::lround(marbles.x[1] * 12.f), 0.8f, modal.gate * sp16);
        for (const DrumInst &D : kDrumInst)
            if (Seq(D.id) && D.t->on && D.t->seq == 1)
            {
                Drums &dr = *D.d;
                if (marbles.rise[0] && dr.v[Drums::kKick].on) dr.Trigger(Drums::kKick, 0.9f);
                if (marbles.rise[1] && dr.v[Drums::kSnare].on) dr.Trigger(Drums::kSnare, 0.7f);
                if (marbles.rise[2])                // X3 high: the open hat
                {
                    int h = unitX(2) > 0.75f ? Drums::kOpen : Drums::kClosed;
                    if (dr.v[h].on) dr.Trigger(h, 0.6f);
                }
            }
    }
    // the step sequencers' trigs due in this block
    beadsStepSeed = false;
    for (int s = 1; s <= kNumSlots; ++s)
    {
        if (!seqs[s].on || !slots[s].inst) continue;
        int rt; float vel;
        for (int i; (i = seqs[s].Due(kBlock, &rt, &vel)) >= 0;) StepFire(s, i, rt, vel);
    }
    // the performance fader, then the slots' LFOs (around what it set)
    PerfStep();
    for (int s = 1; s <= kNumSlots; ++s) LfoStep(s);
    // Tides, every block: the wave lane's notes are its gate (for AD / AR)
    mods::TidesStep(tides, sampleRate / kBlock, wave.notesHeld > 0);
    float *sum = rSum;
    for (int i = 0; i < 16; ++i) sum[i] = 0.f;
    for (int i = 0; i < 4; ++i)
        if (tides.dest[i] > 0 && tides.dest[i] < kNumDest)
            sum[tides.dest[i]] += tides.out[i] * tides.amount[i] * kDest[tides.dest[i]].range;
    for (int d = 1; d < kNumDest; ++d)
        if (kDest[d].id >= 0 && std::fabs(sum[d] - applied[d]) > 1e-4f)
            wave.ModParam((uint16_t)kDest[d].id, sum[d]);
    for (int d = 0; d < kNumDest; ++d) applied[d] = sum[d];
    // ---- the slots: each instance renders into its own buffer (the jobs, which can run on several cores), then its
    // slot's inserts, level and pan; then, in a fixed order, into the mix and the sends, or (the slot Beads takes)
    // into Beads alone (fl_render_end). Samplers render last, each resampling the mix so far.
    for (int k = 0; k < 3; ++k) for (int i = 0; i < kBlock; ++i) sendL[k][i] = sendR[k][i] = 0.f;
    for (Bus &b : buses) { if (b.used) for (int i = 0; i < kBlock; ++i) b.L[i] = b.R[i] = 0.f; b.used = false; }
    rBeadsSlot = Live(8) && beads.on && bdt.src >= 1 && bdt.src <= kNumSlots && bdt.src != instSlot[8] ? bdt.src : 0;
    if (rBeadsSlot) for (int i = 0; i < kBlock; ++i) srcL[i] = srcR[i] = 0.f;
    // osc440 B: rendered while it plays, and for 4 s of tails after it is muted
    if (!wave2.mute) wave2Quiet = 0;
    else if (wave2Quiet != ~0u) ++wave2Quiet;
    for (bool &b : iOn) b = false;
}

// a slot's inserts, level and pan on its instance's block, in place (a job's last step)
static void SlotProcess(int s, float *l, float *r, float extra)
{
    Slot &k = slots[s];
    for (Insert &in : k.ins) if (in.type) in.Process(l, r, kBlock, sampleRate);
    const float g = k.level * extra, gl = g * (k.pan > 0.f ? 1.f - k.pan : 1.f), gr = g * (k.pan < 0.f ? 1.f + k.pan : 1.f);
    const float m1 = k.mute ? 0.f : 1.f;
    if (k.mg == 1.f && m1 == 1.f) { for (int i = 0; i < kBlock; ++i) { l[i] *= gl; r[i] *= gr; } return; }
    // a mute (its machine plays on, in time): faded over the block, no click
    const float m0 = k.mg, dm = (m1 - m0) / kBlock;
    for (int i = 0; i < kBlock; ++i) { const float m = m0 + dm * (i + 1); l[i] *= gl * m; r[i] *= gr * m; }
    k.mg = m1;
}
// then into the mix and the sends, or into Beads (core 0, in the slots' fixed order)
static void SlotMix(int s, const float *l, const float *r)
{
    const Slot &k = slots[s];
    if (s == rBeadsSlot) { for (int i = 0; i < kBlock; ++i) { srcL[i] += l[i]; srcR[i] += r[i]; } return; }
    if (k.out >= 1 && k.out <= kBuses)          // into its bus (cleared at the block's start)
    {
        Bus &b = buses[k.out];
        if (!b.used) { for (int i = 0; i < kBlock; ++i) b.L[i] = b.R[i] = 0.f; b.used = true; }
        for (int i = 0; i < kBlock; ++i) { b.L[i] += l[i]; b.R[i] += r[i]; }
    }
    else for (int i = 0; i < kBlock; ++i) { outL[i] += l[i]; outR[i] += r[i]; }
    for (int j = 0; j < 3; ++j)
        if (k.send[j] > 0.f)
            for (int i = 0; i < kBlock; ++i) { sendL[j][i] += l[i] * k.send[j]; sendR[j][i] += r[i] * k.send[j]; }
}
// The render jobs, independent of each other (they share nothing they write): 0 osc440 A, 1 osc440 B, 2 the drum
// machines, the basses and the modal voice. The last stays one job, in this order: Plaits' drums and Elements draw
// from stmlib's one random generator, so they draw in the same order on any number of cores.
API int fl_render_jobs() { return 3; }
API void fl_render_job(int j)
{
    if (j == 0)
    {
        for (int i = 0; i < kBlock; ++i) waveL[i] = waveR[i] = 0.f;
        if (Live(1)) { wave.Render(waveL, waveR, kBlock); SlotProcess(instSlot[1], waveL, waveR, 1.f); iOn[1] = true; }
        return;
    }
    if (j == 1)
    {
        if (Live(5) && wave2Quiet < (unsigned)(4.f * sampleRate / kBlock))
        {
            float *l = iL[5], *r = iR[5];
            for (int i = 0; i < kBlock; ++i) l[i] = r[i] = 0.f;
            wave2.Render(l, r, kBlock); SlotProcess(instSlot[5], l, r, 1.f); iOn[5] = true;
        }
        return;
    }
    float mono[kBlock];
    // the drum machines and the basses: mono -> VCF -> level
    for (const DrumInst &D : kDrumInst)
        if (Live(D.id) && D.t->on)
        {
            for (int i = 0; i < kBlock; ++i) mono[i] = 0.f;
            D.d->Render(mono, kBlock);
            RunVcf(*D.t, mono, D.d->AllTriggers());
            float *l = iL[D.id], *r = iR[D.id];
            for (int i = 0; i < kBlock; ++i) l[i] = r[i] = mono[i] * D.t->level;
            SlotProcess(instSlot[D.id], l, r, 1.f); iOn[D.id] = true;
        }
    for (const BassInst &B : kBassInst)
        if (Live(B.id) && B.t->on)
        {
            for (int i = 0; i < kBlock; ++i) mono[i] = 0.f;
            B.b->Render(mono, kBlock);
            RunVcf(*B.t, mono, B.b->Triggers());
            float *l = iL[B.id], *r = iR[B.id];
            for (int i = 0; i < kBlock; ++i) l[i] = r[i] = mono[i] * B.t->level;
            SlotProcess(instSlot[B.id], l, r, 1.f); iOn[B.id] = true;
        }
    // the modal voice (while a note is held and until its tail has died away)
    if (Live(7) && modal.Awake())
    {
        float *l = iL[7], *r = iR[7];
        for (int i = 0; i < kBlock; ++i) l[i] = r[i] = 0.f;
        modal.Render(l, r, kBlock); SlotProcess(instSlot[7], l, r, 1.f); iOn[7] = true;
    }
}

API void fl_render_end()
{
    // the jobs' blocks into the mix and the sends, in the slots' fixed order
    static const int kOrder[7] = {1, 5, 3, 9, 6, 10, 7};
    for (int id : kOrder)
        if (iOn[id]) SlotMix(instSlot[id], id == 1 ? waveL : iL[id], id == 1 ? waveR : iR[id]);
    static float bufL[kBlock], bufR[kBlock];
    const int beadsSlot = rBeadsSlot;
    const bool tick = rTick, beadsLane = rLane;
    const float *sum = rSum;
    auto chain = [&](int s, float *l, float *r, float extra) { SlotProcess(s, l, r, extra); SlotMix(s, l, r); };
    auto zero = [&]() { for (int i = 0; i < kBlock; ++i) bufL[i] = bufR[i] = 0.f; };
    // the samplers: sampler B, then A, each resampling the mix so far, then playing (sample -> VCF -> AMP)
    struct SmpInst { Sampler *s; SmpTrack *t; int id; };
    const SmpInst kSmp[2] = {{&smp2, &trk2, 4}, {&smp, &trk, 2}};
    for (const SmpInst &S : kSmp)
    {
        if (!Live(S.id)) continue;
        S.s->Capture(outL, outR, kBlock);
        Sampler &q = *S.s;
        if (S.id == 2 || q.on || q.VoicePos(0) >= 0.f || q.VoicePos(1) >= 0.f || q.VoicePos(2) >= 0.f || q.VoicePos(3) >= 0.f)
        {
            zero();
            q.Render(bufL, bufR, kBlock);
            RunVcf(*S.t, bufL, q.Triggers());
            for (int i = 0; i < kBlock; ++i) bufR[i] = bufL[i];
            chain(instSlot[S.id], bufL, bufR, 1.f);
        }
    }
    // the buses: each its inserts, level, pan, sends, into the mix (after the samplers, before Beads)
    for (int bi = 1; bi <= kBuses; ++bi)
    {
        Bus &b = buses[bi];
        if (!b.used) continue;
        for (Insert &in : b.ins) if (in.type) in.Process(b.L, b.R, kBlock, sampleRate);
        const float gl = b.level * (b.pan > 0.f ? 1.f - b.pan : 1.f), gr = b.level * (b.pan < 0.f ? 1.f + b.pan : 1.f);
        for (int i = 0; i < kBlock; ++i) { b.L[i] *= gl; b.R[i] *= gr; outL[i] += b.L[i]; outR[i] += b.R[i]; }
        for (int j = 0; j < 3; ++j)
            if (b.send[j] > 0.f)
                for (int i = 0; i < kBlock; ++i) { sendL[j][i] += b.L[i] * b.send[j]; sendR[j][i] += b.R[i] * b.send[j]; }
    }
    // Beads: on the mix in place (its slot's inserts after it), or on a slot / the external input, through its slot
    if (Live(8) && beads.on)
    {
        mods::BeadsState b = beads;
        auto cl = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
        b.time = cl(b.time + sum[9]); b.size = cl(b.size + sum[10]);
        b.pitch = std::fmax(-24.f, std::fmin(24.f, b.pitch + sum[11])); b.density = cl(b.density + sum[12]);
        // seeds: 1 osc440's notes, 2 every 16th, 3 its own lane's hits
        bool seed = beads.seed == 1 ? wave.noteOns != lastNoteOns : beads.seed == 2 ? tick : beads.seed == 3 ? beadsLane : false;
        seed = seed || beadsStepSeed;           // its step sequencer's trigs
        const int s = instSlot[8];
        if (bdt.src == kBeadsMix)
        {
            mods::BeadsProcess(b, outL, outR, kBlock, seed);
            for (Insert &in : slots[s].ins) if (in.type) in.Process(outL, outR, kBlock, sampleRate);
        }
        else
        {
            if (bdt.src == kBeadsExt) for (int i = 0; i < kBlock; ++i) { srcL[i] = inL[i]; srcR[i] = inR[i]; }
            else if (!beadsSlot) for (int i = 0; i < kBlock; ++i) srcL[i] = srcR[i] = 0.f;   // its own slot / none
            mods::BeadsProcess(b, srcL, srcR, kBlock, seed);
            chain(s, srcL, srcR, bdt.level);
        }
        beads.inLevel = b.inLevel; beads.outLevel = b.outLevel;
    }
    lastNoteOns = wave.noteOns;
    // the master's input for this block: the mix and the sends (fl_render_master, maybe on another core)
    Master &m = master[k_master = (k_master + 1) & 1];
    for (int i = 0; i < kBlock; ++i) { m.L[i] = outL[i]; m.R[i] = outR[i]; }
    for (int j = 0; j < 3; ++j) for (int i = 0; i < kBlock; ++i) { m.sL[j][i] = sendL[j][i]; m.sR[j][i] = sendR[j][i]; }
    m.bpm = clk.bpm;
}

// The master: the sends' returns, the soft limit, the Vinyl Sim, on the block fl_render_end left (k: fl_render_end's
// return), into the output (fl_left / fl_right). Nothing here draws random numbers or touches what the next block's
// begin and jobs do, so it can run on its own core one block behind.
API int fl_render_last() { return k_master; }
API void fl_render_master(int k)
{
    Master &m = master[k & 1];
    sendFx.Process(m.sL[0], m.sR[0], m.sL[1], m.sR[1], m.L, m.R, kBlock, m.bpm);
    sendFx.ProcessChorus(m.sL[2], m.sR[2], m.L, m.R, kBlock);
    if (mst.on) mst.comp.Process(m.L, m.R, kBlock, sampleRate);   // the master compressor
    for (int i = 0; i < kBlock; ++i)   // soft limit above 0.8 so the sum stays inside +-1
    {
        float *p[2] = {&m.L[i], &m.R[i]};
        for (float *x : p)
        {
            float a = std::fabs(*x);
            if (a > 0.8f) *x = std::copysign(0.8f + 0.2f * std::tanh((a - 0.8f) * 5.f), *x);
        }
    }
    if (vin.on) vinyl.ProcessFloat(m.L, m.R, kBlock, vin.gin, vin.gout);
    for (int i = 0; i < kBlock; ++i) { finL[i] = m.L[i]; finR[i] = m.R[i]; }
}

// one block, all on this core: the jobs in order (the page, the host renderer)
API void fl_render()
{
    fl_render_begin();
    for (int j = 0; j < fl_render_jobs(); ++j) fl_render_job(j);
    fl_render_end();
    fl_render_master(fl_render_last());
}

// ---- the Vinyl Sim: 0 on, 1 comp, 2 noise, 3 wow (0..127), 4 input, 5 output (dB), 6 compressor (0 firmware,
// 1 reconstructed; a change clears its state, as the page's does)
API void fl_vin_set(int key, float v)
{
    switch (key)
    {
    case 0: vin.on = v > 0.5f; break;
    case 1: vin.comp = (int)v; break;
    case 2: vin.noise = (int)v; break;
    case 3: vin.wow = (int)v; break;
    case 4: vin.gin = std::pow(10.0, v / 20.0); vin.inDb = v; return;
    case 5: vin.gout = std::pow(10.0, v / 20.0); vin.outDb = v; return;
    case 6: if ((v > 0.5f) != vinyl.recon()) { vinyl.Reset(); vinyl.SetRecon(v > 0.5f); } return;
    default: return;
    }
    vinyl.SetKnobs(vin.comp, vin.noise, vin.wow);
}
// the lowest compressor gain since the last call (1 = no reduction)
API float fl_vin_gain() { return vinyl.TakeMinGain(); }
API float *fl_left() { return finL; }
// the external input: the platform writes FL_BLOCK frames here before each fl_render (Beads' input 8)
API float *fl_in_left() { return inL; }
API float *fl_in_right() { return inR; }
API float *fl_right() { return finR; }
API int fl_block() { return kBlock; }

// the sst-filters models filter 1 and 2 choose from (osc440 parameters 20 and 21)
API int fl_num_filters() { return synth::SstFilter::models(); }
API const char *fl_filter_name(int i) { return synth::SstFilter::model_name(i); }
API void fl_set(int id, float v)
{
    if (id == 4) clk.bpm = v;   // tempo
    if (id == 7) clk.swing = v < 0.f ? 0.f : (v > 0.4f ? 0.4f : v);
}
// read back: 4 tempo, 7 swing, 20 Beads on, 30 Vinyl Sim on, 31 comp, 32 noise, 33 wow, 34 input dB, 35 output dB,
// 36 reconstructed compressor
API float fl_get(int id)
{
    switch (id)
    {
    case 4: return clk.bpm; case 7: return clk.swing; case 20: return beads.on ? 1.f : 0.f;
    case 30: return vin.on ? 1.f : 0.f; case 31: return (float)vin.comp; case 32: return (float)vin.noise;
    case 33: return (float)vin.wow; case 34: return vin.inDb; case 35: return vin.outDb; case 36: return vinyl.recon() ? 1.f : 0.f;
    }
    return 0.f;
}
API int fl_step() { return clk.step; }
API int fl_bar() { return clk.bar; }

// ---- the osc440 tracks: fl_wave_sel picks which one the fl_wave_* calls address (0 track 1, 1 track 5)
static WaveLane &W() { return waveSel ? wave2 : wave; }
API void fl_wave_sel(int i) { waveSel = i ? 1 : 0; }
API float *fl_wbuf() { return wbuf; }
API void fl_wave_preset(int count) { W().LoadPreset(wbuf, count > 256 ? 256 : count); }
API void fl_wave_set(int id, float v) { W().SetParam((uint16_t)id, v); }
API float fl_wave_get(int id) { return W().Param((uint16_t)id); }
API void fl_wave_cfg(int k, float v)
{
    switch (k)
    {
    case 0: W().mode = (int)v; break;
    case 1: W().octave = (int)v; break;
    case 2: W().gate = v; break;
    case 3: W().volume = std::pow(10.f, v / 20.f); break;
    case 4: W().mute = v > 0.5f; if (W().mute) W().AllNotesOff(); break;
    case 5: g_progression = (int)v; break;   // the song's: every track follows it
    }
}
// read back: 0 style, 1 octave, 2 gate, 3 volume (dB), 4 muted, 5 the progression, 6 steps, 7 hits, 8 rotate
API float fl_wave_cfg_get(int k)
{
    WaveLane &w = W();
    switch (k)
    {
    case 0: return (float)w.mode; case 1: return (float)w.octave; case 2: return w.gate;
    case 3: return 20.f * std::log10(w.volume > 1e-6f ? w.volume : 1e-6f); case 4: return w.mute ? 1.f : 0.f;
    case 5: return (float)g_progression; case 6: return (float)w.steps; case 7: return (float)w.hits; case 8: return (float)w.rotate;
    }
    return 0.f;
}
API void fl_wave_euclid(int n, int k, int r) { W().steps = n; W().hits = k; W().rotate = r; }
API float *fl_wave_points(int table, float pos) { return (float *)W().WavePoints(table, pos); }
API int fl_wave_chord() { return W().lastChord; }
API int fl_wave_held() { return W().notesHeld; }
API float *fl_wave_live() { return (float *)W().Live(); }
API float *fl_wleft() { return waveL; }
API float *fl_wright() { return waveR; }

// ---- shift register, Marbles, Tides, Beads
// group: 0 shift, 1 marbles, 2 tides, 3 beads, 4 tides routing (key = output, value = dest), 5 tides amount
// Beads (track 8): 0 on, 1 time, 2 size, 3 shape, 4 pitch, 5 density, 6 feedback, 7 dry / wet, 8 reverb, 9 freeze,
// 10 quality, 11 seeds (0 none, 1 osc440's notes, 2 every 16th, 3 its lane), 12 input (0 the mix, 1-8 a slot,
// 9 external), 13 its level into the mix (not on the mix), 14 steps, 15 hits, 16 rotate, 17 the codec's hiss (0 none,
// 1 the module's, up to 4)
API void fl_mod_set(int group, int key, float v)
{
    switch (group)
    {
    case 0:
        switch (key) { case 0: shiftReg.length = (int)v; break; case 1: shiftReg.change = v; break;
                       case 2: shiftReg.range = (int)v; break; case 3: shiftReg.scale = (int)v; break;
                       case 4: shiftReg.gateMode = (int)v; break; }
        break;
    case 1:
        switch (key) { case 0: marbles.model = (int)v; break; case 1: marbles.rateIndex = (int)v; break;
                       case 2: marbles.bias = v; break; case 3: marbles.jitter = v; break; case 4: marbles.dejaVu = v; break;
                       case 5: marbles.length = (int)v; break; case 6: marbles.spread = v; break; case 7: marbles.xbias = v; break;
                       case 8: marbles.steps = v; break; case 9: marbles.scale = (int)v; break; case 10: marbles.range = (int)v; break; }
        break;
    case 2:
        switch (key) { case 0: tides.rateHz = v; break; case 1: tides.shape = v; break; case 2: tides.slope = v; break;
                       case 3: tides.smooth = v; break; case 4: tides.shift = v; break; case 5: tides.rampMode = (int)v; break;
                       case 6: tides.outputMode = (int)v; break; }
        break;
    case 3:
        switch (key) { case 0: beads.on = v > 0.5f; break; case 1: beads.time = v; break; case 2: beads.size = v; break;
                       case 3: beads.shape = v; break; case 4: beads.pitch = v; break; case 5: beads.density = v; break;
                       case 6: beads.feedback = v; break; case 7: beads.dryWet = v; break; case 8: beads.reverb = v; break;
                       case 9: beads.freeze = v > 0.5f; break; case 10: beads.quality = (int)v; break; case 11: beads.seed = (int)v; break;
                       case 12: bdt.src = (int)v < 0 || (int)v > 9 ? 0 : (int)v; break; case 13: bdt.level = v; break;
                       case 14: bdt.steps = (int)v; break; case 15: bdt.hits = (int)v; break; case 16: bdt.rot = (int)v; break;
                       case 17: beads.hiss = v < 0.f ? 0.f : v > 4.f ? 4.f : v; break; }
        break;
    case 4: if (key >= 0 && key < 4) tides.dest[key] = (int)v; break;
    case 5: if (key >= 0 && key < 4) tides.amount[key] = v; break;
    }
}

// read back what fl_mod_set set (the same groups and keys)
API float fl_mod_get(int group, int key)
{
    switch (group)
    {
    case 0: { const float k[5] = {(float)shiftReg.length, shiftReg.change, (float)shiftReg.range, (float)shiftReg.scale, (float)shiftReg.gateMode};
              return key >= 0 && key < 5 ? k[key] : 0.f; }
    case 1: { const float k[11] = {(float)marbles.model, (float)marbles.rateIndex, marbles.bias, marbles.jitter, marbles.dejaVu,
                                   (float)marbles.length, marbles.spread, marbles.xbias, marbles.steps, (float)marbles.scale, (float)marbles.range};
              return key >= 0 && key < 11 ? k[key] : 0.f; }
    case 2: { const float k[7] = {tides.rateHz, tides.shape, tides.slope, tides.smooth, tides.shift, (float)tides.rampMode, (float)tides.outputMode};
              return key >= 0 && key < 7 ? k[key] : 0.f; }
    case 3: { const float k[18] = {beads.on ? 1.f : 0.f, beads.time, beads.size, beads.shape, beads.pitch, beads.density, beads.feedback,
                                   beads.dryWet, beads.reverb, beads.freeze ? 1.f : 0.f, (float)beads.quality, (float)beads.seed,
                                   (float)bdt.src, bdt.level, (float)bdt.steps, (float)bdt.hits, (float)bdt.rot, beads.hiss};
              return key >= 0 && key < 18 ? k[key] : 0.f; }
    case 4: return key >= 0 && key < 4 ? (float)tides.dest[key] : 0.f;
    case 5: return key >= 0 && key < 4 ? tides.amount[key] : 0.f;
    }
    return 0.f;
}

// [0] register, [1] length, [2..17] last 16 shift notes, [18..20] Marbles t1-t3, [21..23] X1-X3 volts,
// [24..27] Tides outputs, [28] Beads in peak, [29] Beads out peak
API float *fl_mod_info()
{
    modInfo[0] = shiftReg.reg; modInfo[1] = shiftReg.length;
    for (int i = 0; i < 16; ++i)
    {
        int k = shiftReg.histN - 16 + i;
        modInfo[2 + i] = k >= 0 ? (float)shiftReg.history[k] : -1.f;
    }
    for (int i = 0; i < 3; ++i) { modInfo[18 + i] = marbles.t[i] ? 1.f : 0.f; modInfo[21 + i] = marbles.x[i]; }
    for (int i = 0; i < 4; ++i) modInfo[24 + i] = tides.out[i];
    modInfo[28] = beads.inLevel; modInfo[29] = beads.outLevel;
    return modInfo;
}

// ---- the samplers: fl_smp_sel picks which one the fl_smp_* calls address (0 track 2, 1 track 4)
static Sampler &S() { return smpSel ? smp2 : smp; }
API float fl_trk_get(int t, int key);
static SmpTrack &ST() { return smpSel ? trk2 : trk; }
API void fl_smp_sel(int i) { smpSel = i ? 1 : 0; }
// keys: 0 start, 1 end, 2 pitch, 3 level, 4 attack ms, 5 decay ms, 6 mode, 7 slices, 8 order, 9 reverse, 10 on,
//       11 steps, 12 hits, 13 rotate, 14 fine (cents), 15 pitch mode, 16 auto slices, 17 sensitivity,
//       KEYS (mode 2): 31 zone 0's root (MIDI), 32 semitones between zones, 33 layers (1, 2), 34 octave, 35 pattern,
//       36 gate (16ths)
API void fl_smp_set(int key, float v)
{
    switch (key)
    {
    case 0: S().start = v; break; case 1: S().end = v; break; case 2: S().pitch = v; break; case 3: S().level = v; break;
    case 4: S().attackMs = v; break; case 5: S().decayMs = v; break; case 6: S().mode = (int)v; break;
    case 7: S().slices = (int)v; break; case 8: S().order = (int)v; break; case 9: S().reverse = v > 0.5f; break;
    case 10: S().on = v > 0.5f; break; case 11: S().steps = (int)v; break; case 12: S().hits = (int)v; break;
    case 13: S().rotate = (int)v; break;
    case 14: S().fine = v; break; case 15: S().pitchMode = (int)v; break;
    case 16: S().autoSlice = v > 0.5f; break; case 17: S().sens = v; break;
    case 31: S().keyRoot = (int)v; break; case 32: S().keySpan = (int)v; break; case 33: S().layers = v > 1.5f ? 2 : 1; break;
    case 34: S().octave = (int)v; break; case 35: S().pattern = (int)v; break; case 36: S().gate = v; break;
    // the sampler track: sequencer, VCF
    case 20: ST().seq = (int)v; break;
    case 21: case 22: ST().model[key - 21] = (int)v; break;
    case 23: case 24: ST().cut[key - 23] = v; break;
    case 25: case 26: ST().res[key - 25] = v; break;
    case 27: ST().parallel = v > 0.5f; break;
    case 28: ST().drive = v; break;
    case 29: ST().envAmt = v; break;
    case 30: ST().envMs = v < 1.f ? 1.f : v; break;
    }
    S().Update();
}
API float fl_smp_get(int key)
{
    Sampler &p = S();
    switch (key)
    {
    case 0: return p.start; case 1: return p.end; case 2: return p.pitch; case 3: return p.level;
    case 4: return p.attackMs; case 5: return p.decayMs; case 6: return (float)p.mode; case 7: return (float)p.slices;
    case 8: return (float)p.order; case 9: return p.reverse; case 10: return p.on; case 11: return (float)p.steps;
    case 12: return (float)p.hits; case 13: return (float)p.rotate; case 14: return p.fine; case 15: return (float)p.pitchMode;
    case 16: return p.autoSlice; case 17: return p.sens;
    case 31: return (float)p.keyRoot; case 32: return (float)p.keySpan; case 33: return (float)p.layers;
    case 34: return (float)p.octave; case 35: return (float)p.pattern; case 36: return p.gate;
    case 37: return (float)p.LastNote();
    }
    // 20 the track's sequencer, 21..30 its VCF: fl_trk_get's 2 and 10..19
    return key == 20 ? fl_trk_get(smpSel ? 4 : 2, 2) : key >= 21 && key <= 30 ? fl_trk_get(smpSel ? 4 : 2, key - 11) : 0.f;
}
API float *fl_smp_ram() { return S().Ram(); }
API int fl_smp_cap() { return S().Capacity(); }
API int fl_smp_len() { return S().Length(); }
API void fl_smp_loaded(int frames) { S().SetLength(frames); }
API void fl_smp_demo() { if (smpSel) smp2.MakeKeysDemo(); else smp.MakeDemo(); }
// 0 the drum break, 1 the mallet notes, 2 the electric piano multisample (KEYS)
API void fl_smp_demo_kind(int k) { if (k == 2) S().MakeMultiDemo(); else if (k) S().MakeKeysDemo(); else S().MakeDemo(); }
// KEYS: a note (MIDI), as from a keyboard
API void fl_smp_note(int note, float vel) { S().Note(note, vel, S().gate * sampleRate * 60.0 / clk.bpm / 4.0); }
// KEYS: the slice a note plays at a velocity (-1 none)
API int fl_smp_zone(int note, float vel) { return S().Zone(note, vel, nullptr); }
API void fl_smp_arm(int bars) { S().Arm(bars); }
API void fl_smp_trigger(int slice) { S().Trigger(slice); }
// [0..3] voice positions (0..1, -1 idle), [4] last slice, [5] rec state, [6] rec progress, [7] length (frames),
// [8] triggers, [9] 1 when a recording just finished, [10] slices n, [11..11+n] slice edges (0..1), [28] KEYS: the
// last note (-1 none)
API float *fl_smp_info()
{
    for (int v = 0; v < 4; ++v) smpInfo[v] = S().VoicePos(v);
    smpInfo[4] = (float)S().LastSlice(); smpInfo[5] = (float)S().RecState(); smpInfo[6] = S().RecProgress();
    smpInfo[7] = (float)S().Length(); smpInfo[8] = (float)S().Triggers(); smpInfo[9] = S().TakeRecorded() ? 1.f : 0.f;
    int n = S().NumSlices(); smpInfo[10] = (float)n;
    for (int i = 0; i <= n; ++i) smpInfo[11 + i] = S().Length() ? (float)S().SliceStart(i) / S().Length() : 0.f;
    smpInfo[28] = (float)S().LastNote();
    return smpInfo;
}
API uint8_t *fl_smp_overview(int cols) { if (cols > 256) cols = 256; S().Overview(smpOv, cols); return smpOv; }

// ---- the drum track (3) and the mono bass (6)
// drum voice 0 kick, 1 snare, 2 closed hat, 3 open hat; keys: 0 model, 1 note, 2 tone, 3 decay, 4 extra, 5 level,
// 6 on, 7 steps, 8 hits, 9 rotate
static Drums &DR() { return drumSel ? drums2 : drums; }
API void fl_drum_sel(int i) { drumSel = i ? 1 : 0; }
API void fl_drum_set(int voice, int key, float v)
{
    if (voice < 0 || voice >= Drums::kVoices) return;
    Drums::Voice &d = DR().v[voice];
    switch (key)
    {
    case 0: d.model = (int)v; break; case 1: d.note = v; break; case 2: d.tone = v; break; case 3: d.decay = v; break;
    case 4: d.extra = v; break; case 5: d.level = v; break; case 6: d.on = v > 0.5f; break;
    case 7: d.steps = (int)v; break; case 8: d.hits = (int)v; break; case 9: d.rot = (int)v; break;
    }
}
API float fl_drum_get(int voice, int key)
{
    if (voice < 0 || voice >= Drums::kVoices) return 0.f;
    const Drums::Voice &d = DR().v[voice];
    const float k[10] = {(float)d.model, d.note, d.tone, d.decay, d.extra, d.level, d.on ? 1.f : 0.f, (float)d.steps,
                         (float)d.hits, (float)d.rot};
    return key >= 0 && key < 10 ? k[key] : 0.f;
}
API void fl_drum_trigger(int voice) { DR().Trigger(voice, 0.8f); }

// tracks with a VCF: 2 the sampler, 3 the drums, 4 the second sampler, 6 the bass. Keys: 0 on, 1 level (linear),
// 2 sequencer (0 its Euclid, 1 Marbles, 2 shift register), 10 / 11 filter models, 12 / 13 cutoffs (MIDI notes),
// 14 / 15 resonances, 16 parallel, 17 drive, 18 filter envelope (semitones), 19 its decay (ms).
// The bass: 20 wave, 21 sub, 22 glide ms, 23 attack ms, 24 decay ms, 25 sustain, 26 release ms, 27 gate (16ths),
// 28 octave, 29 pattern (0 root, 1 octaves, 2 root-fifth, 3 arp), 30 steps, 31 hits, 32 rotate.
// 9 the second drum machine and 10 the second bass: as 3 and 6.
static SmpTrack *TrackOf(int t) { return t == 2 ? &trk : t == 3 ? &drumTrk : t == 4 ? &trk2 : t == 6 ? &bassTrk : t == 9 ? &drumTrk2 : t == 10 ? &bassTrk2 : nullptr; }
// Track 7, the modal voice: 0 on, 1 level, 2 sequencer; Elements: 40 model (0 modal, 1 string, 2 strings),
// 41 contour, 42 bow, 43 bow timbre, 44 blow, 45 flow, 46 blow timbre, 47 strike, 48 mallet, 49 strike timbre,
// 50 geometry, 51 brightness, 52 damping, 53 position, 54 space (all 0..1); 55 gate (16ths), 56 octave,
// 57 pattern (0 root, 1 up, 2 up-down, 3 random chord tones), 58 steps, 59 hits, 60 rotate.
static float *ModalParam(int key)
{
    float *k[] = {&modal.contour, &modal.bow, &modal.bowTimbre, &modal.blow, &modal.flow, &modal.blowTimbre,
                  &modal.strike, &modal.mallet, &modal.strikeTimbre, &modal.geometry, &modal.brightness,
                  &modal.damping, &modal.position, &modal.space};
    return key >= 41 && key <= 54 ? k[key - 41] : nullptr;
}
static int *ModalInt(int key)
{
    int *k[] = {&modal.octave, &modal.pattern, &modal.steps, &modal.hits, &modal.rot};
    return key == 40 ? &modal.model : key == 2 ? &modal.seq : key >= 56 && key <= 60 ? k[key - 56] : nullptr;
}
API void fl_trk_set(int t, int key, float v)
{
    if (t == 7)
    {
        auto cl = [](float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); };
        if (key == 0) modal.on = v > 0.5f;
        else if (key == 1) modal.level = v;
        else if (key == 55) modal.gate = v;
        else if (float *f = ModalParam(key)) *f = cl(v);
        else if (int *i = ModalInt(key)) *i = (int)v;
        return;
    }
    SmpTrack *p = TrackOf(t);
    if (!p) return;
    SmpTrack &k = *p;
    switch (key)
    {
    case 0: if (t == 2) smp.on = v > 0.5f; else if (t == 4) smp2.on = v > 0.5f; else k.on = v > 0.5f; break;
    case 1: if (t == 2) smp.level = v; else if (t == 4) smp2.level = v; else k.level = v; break;
    case 2: k.seq = (int)v; break;
    case 10: case 11: k.model[key - 10] = (int)v; break;
    case 12: case 13: k.cut[key - 12] = v; break;
    case 14: case 15: k.res[key - 14] = v; break;
    case 16: k.parallel = v > 0.5f; break;
    case 17: k.drive = v; break;
    case 18: k.envAmt = v; break;
    case 19: k.envMs = v < 1.f ? 1.f : v; break;
    }
    MonoBass &bass = t == 10 ? bass2 : ::bass;
    if (t == 6 || t == 10)
        switch (key)
        {
        case 20: bass.wave = v; break; case 21: bass.sub = v; break; case 22: bass.glideMs = v; break;
        case 23: bass.attackMs = v; break; case 24: bass.decayMs = v; break; case 25: bass.sustain = v; break;
        case 26: bass.releaseMs = v; break; case 27: bass.gate = v; break; case 28: bass.octave = (int)v; break;
        case 29: bass.pattern = (int)v; break; case 30: bass.steps = (int)v; break; case 31: bass.hits = (int)v; break;
        case 32: bass.rot = (int)v; break;
        }
    if (t == 2 || t == 4) (t == 2 ? smp : smp2).Update();
}
API float fl_trk_get(int t, int key)
{
    if (t == 7)
    {
        if (key == 0) return modal.on ? 1.f : 0.f;
        if (key == 1) return modal.level;
        if (key == 55) return modal.gate;
        if (float *f = ModalParam(key)) return *f;
        if (int *i = ModalInt(key)) return (float)*i;
        return 0.f;
    }
    SmpTrack *p = TrackOf(t);
    if (!p) return 0.f;
    const SmpTrack &k = *p;
    switch (key)
    {
    case 0: return t == 2 ? smp.on : t == 4 ? smp2.on : k.on;
    case 1: return t == 2 ? smp.level : t == 4 ? smp2.level : k.level;
    case 2: return (float)k.seq;
    case 10: case 11: return (float)k.model[key - 10];
    case 12: case 13: return k.cut[key - 12];
    case 14: case 15: return k.res[key - 14];
    case 16: return k.parallel ? 1.f : 0.f;
    case 17: return k.drive;
    case 18: return k.envAmt;
    case 19: return k.envMs;
    }
    const MonoBass &bass = t == 10 ? bass2 : ::bass;
    if (t == 6 || t == 10)
    {
        const float b[13] = {bass.wave, bass.sub, bass.glideMs, bass.attackMs, bass.decayMs, bass.sustain, bass.releaseMs,
                             bass.gate, (float)bass.octave, (float)bass.pattern, (float)bass.steps, (float)bass.hits,
                             (float)bass.rot};
        if (key >= 20 && key <= 32) return b[key - 20];
    }
    return 0.f;
}
// live state for the page and the display: [0..3] drum voice triggers, [4] bass triggers, [5] the bass's note
// (-1 none), [6] 1 while it sounds, [7] track 5's held notes, [8] track 5's chord, [9] the second sampler's
// triggers, [10] its last slice, [11] the progression, [12] the modal voice's triggers, [13] its note (-1 none),
// [14] 1 while it renders, [15] its exciter meter, [16] its resonator meter, [17..20] the second drum machine's
// voice triggers, [21] the second bass's triggers, [22] its note, [23] 1 while it sounds, [24] 1 while the modal
// voice's gate is held
static float trkInfo[28];
API float *fl_trk_info()
{
    for (int v = 0; v < Drums::kVoices; ++v) trkInfo[v] = (float)drums.Triggers(v);
    trkInfo[4] = (float)bass.Triggers(); trkInfo[5] = (float)bass.CurrentNote(); trkInfo[6] = bass.Sounding() ? 1.f : 0.f;
    trkInfo[7] = (float)wave2.notesHeld; trkInfo[8] = (float)wave2.lastChord;
    trkInfo[9] = (float)smp2.Triggers(); trkInfo[10] = (float)smp2.LastSlice(); trkInfo[11] = (float)g_progression;
    trkInfo[12] = (float)modal.Triggers(); trkInfo[13] = (float)modal.CurrentNote(); trkInfo[14] = modal.Awake() ? 1.f : 0.f;
    trkInfo[15] = modal.Exciter(); trkInfo[16] = modal.Resonator();
    for (int v = 0; v < Drums::kVoices; ++v) trkInfo[17 + v] = (float)drums2.Triggers(v);
    trkInfo[24] = modal.Gate() ? 1.f : 0.f;
    trkInfo[21] = (float)bass2.Triggers(); trkInfo[22] = (float)bass2.CurrentNote(); trkInfo[23] = bass2.Sounding() ? 1.f : 0.f;
    return trkInfo;
}
API int fl_num_progressions() { return chords::kCount; }
API const char *fl_progression_name(int p) { return chords::Name(p); }
API const char *fl_chord_name(int p, int i) { return chords::ChordName(p, i); }

// ---- the slots (a Tonverk's tracks) and the sends
// 6 its output (0 the master, 1 / 2 bus 1 / 2), 7 send C (the chorus).
// fl_slot_set (s, key, v), s 1..8: 0 the machine (0 none, 1 osc440, 2 sampler, 3 drums, 4 bass, 5 modal, 6 Beads: the
// slot takes a free instance of it, or keeps what it has if none is free), 2 level, 3 pan (-1..1), 4 / 5 sends A / B,
// 10 insert 1's type (Insert::Type: its defaults), 11-13 its controls, 20 insert 2's type, 21-23 its controls.
// fl_slot_get: the same, and 1 the instance it plays (0 none).
API void fl_slot_set(int s, int key, float v)
{
    if (s < 1 || s > kNumSlots) return;
    Slot &k = slots[s];
    switch (key)
    {
    case 0:
    {
        const int want = (int)v;
        if (want == kInstKind[k.inst]) return;
        if (want <= kNone || want >= kMachines) { k.inst = 0; SlotMap(); return; }
        for (int i = 1; i <= kNumInst; ++i)
            if (kInstKind[i] == want && !instSlot[i]) { k.inst = i; SlotMap(); return; }
        return;     // none free
    }
    case 1:         // that instance itself (a project's load): if it is free
    {
        const int i = (int)v;
        if (i == k.inst || i < 0 || i > kNumInst || (i && instSlot[i])) return;
        k.inst = i; SlotMap(); return;
    }
    case 2: k.level = v < 0.f ? 0.f : v; break;
    case 3: k.pan = v < -1.f ? -1.f : v > 1.f ? 1.f : v; break;
    case 4: case 5: k.send[key - 4] = v < 0.f ? 0.f : v > 1.f ? 1.f : v; break;
    case 6: k.out = v < 0.f ? 0 : v > kBuses ? kBuses : (int)v; break;
    case 7: k.send[2] = v < 0.f ? 0.f : v > 1.f ? 1.f : v; break;
    case 8: k.mute = v > 0.5f; break;
    case 10: case 20: k.ins[key / 10 - 1].SetType((int)v); break;
    case 11: case 12: case 13: k.ins[0].p[key - 11] = v; break;
    case 21: case 22: case 23: k.ins[1].p[key - 21] = v; break;
    }
}
API float fl_slot_get(int s, int key)
{
    if (s < 1 || s > kNumSlots) return 0.f;
    const Slot &k = slots[s];
    switch (key)
    {
    case 0: return (float)kInstKind[k.inst];
    case 1: return (float)k.inst;
    case 2: return k.level; case 3: return k.pan; case 4: case 5: return k.send[key - 4];
    case 6: return (float)k.out; case 7: return k.send[2]; case 8: return k.mute ? 1.f : 0.f;
    case 9: return (float)TrigCount(k.inst);     // its machine's trigs so far (for the displays)
    case 10: case 20: return (float)k.ins[key / 10 - 1].type;
    case 11: case 12: case 13: return k.ins[0].p[key - 11];
    case 21: case 22: case 23: return k.ins[1].p[key - 21];
    }
    return 0.f;
}
// the slot an instance plays in (0: none)
API int fl_inst_slot(int inst) { return inst >= 1 && inst <= kNumInst ? instSlot[inst] : 0; }
// the sends: k 0 the reverb (0 size, 1 tone, 2 return), k 1 the delay (0 time in 16ths, 1 feedback, 2 tone, 3 return,
// 4 ping-pong), k 2 the chorus (0 rate, 1 depth, 2 return)
API void fl_send_set(int k, int key, float v)
{
    SendFx &f = sendFx;
    if (k == 2) { switch (key) { case 0: f.choRate = v; break; case 1: f.choDepth = v; break; case 2: f.choReturn = v; break; } return; }
    if (k == 0) switch (key) { case 0: f.revSize = v; break; case 1: f.revTone = v; break; case 2: f.revReturn = v; break; }
    else switch (key) { case 0: f.dlyTime = v; break; case 1: f.dlyFeedback = v; break; case 2: f.dlyTone = v; break;
                        case 3: f.dlyReturn = v; break; case 4: f.dlyPing = v > 0.5f; break; }
}
API float fl_send_get(int k, int key)
{
    const SendFx &f = sendFx;
    if (k == 2) { const float a[3] = {f.choRate, f.choDepth, f.choReturn}; return key >= 0 && key < 3 ? a[key] : 0.f; }
    if (k == 0) { const float a[3] = {f.revSize, f.revTone, f.revReturn}; return key >= 0 && key < 3 ? a[key] : 0.f; }
    const float a[5] = {f.dlyTime, f.dlyFeedback, f.dlyTone, f.dlyReturn, f.dlyPing ? 1.f : 0.f};
    return key >= 0 && key < 5 ? a[key] : 0.f;
}

// ---- the step sequencers: per slot (1..8). fl_seq_set (s, key, v): 0 on (turned on empty, it takes the machine's
// lane: its hits become trigs), 1 length (1..64), 2 speed (0 x2, 1 x1, 2 x1/2, 3 x1/4); s 0, key 9: FILL.
// fl_step_set (s, step, key, v): 0 on, 1 note, 2 velocity, 3 length, 4 micro-timing, 5 condition, 6 retrigs,
// 7 their rate, 10-13 the locks' parameters (codes as LockGet's, -1 none), 20-23 their values (stepseq.h).
static void SeqFromLane(int s)
{
    StepSeq &q = seqs[s];
    const int inst = slots[s].inst;
    q.len = 16;
    for (int i = 0; i < 16; ++i)
    {
        StepTrig &t = q.s[i];
        t = StepTrig();
        switch (kInstKind[inst])
        {
        case kMOsc: t.on = (inst == 5 ? wave2 : wave).Hit(i); break;
        case kMSmp: { const Sampler &m = inst == 4 ? smp2 : smp; t.on = m.Hit(i); t.note = m.mode == 2 ? 0 : -1; break; }
        case kMDrums:
        {
            const Drums &D = *kDrumInst[inst == 9].d;
            int m = 0;
            for (int v = 0; v < Drums::kVoices; ++v) if (D.v[v].on && D.Hit(v, i)) m |= 1 << v;
            t.on = m != 0; t.note = (int8_t)m;
            break;
        }
        case kMBass: t.on = kBassInst[inst == 10].b->Hit(i); break;
        case kMModal: t.on = modal.Hit(i); break;
        case kMBeads: t.on = BeadsHit(i); break;
        }
        if (t.on) t.vel = i % 4 == 0 ? 0.95f : 0.75f;
    }
}
API void fl_seq_set(int s, int key, float v)
{
    if (s == 0 && key == 9) { StepSeq::fill = v > 0.5f; return; }
    if (s < 1 || s > kNumSlots) return;
    StepSeq &q = seqs[s];
    switch (key)
    {
    case 0:
        if ((v > 0.5f) == q.on) return;
        if (v > 0.5f && q.Empty()) SeqFromLane(s);
        q.on = v > 0.5f;
        if (!q.on) LocksRestore(s);
        break;
    case 1: q.len = v < 1.f ? 1 : v > 64.f ? 64 : (int)v; break;
    case 2: q.speed = v < 0.f ? 0 : v > 3.f ? 3 : (int)v; break;
    }
}
API float fl_seq_get(int s, int key)
{
    if (s == 0 && key == 9) return StepSeq::fill ? 1.f : 0.f;
    if (s < 1 || s > kNumSlots) return 0.f;
    const StepSeq &q = seqs[s];
    return key == 0 ? (q.on ? 1.f : 0.f) : key == 1 ? (float)q.len : key == 2 ? (float)q.speed : 0.f;
}
API int fl_seq_pos(int s) { return s >= 1 && s <= kNumSlots && seqs[s].on ? seqs[s].Pos() : -1; }
API void fl_seq_lane(int s) { if (s >= 1 && s <= kNumSlots && slots[s].inst) SeqFromLane(s); }
API void fl_seq_clear(int s) { if (s >= 1 && s <= kNumSlots) for (StepTrig &t : seqs[s].s) t = StepTrig(); }
static void StepSetT(StepTrig &t, int key, float v)
{
    auto cl = [](float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; };
    switch (key)
    {
    case 0: t.on = v > 0.5f; break;
    case 1: t.note = (int8_t)cl(v, -48.f, 48.f); break;
    case 2: t.vel = cl(v, 0.f, 1.f); break;
    case 3: t.len = cl(v, 0.0625f, 16.f); break;
    case 4: t.micro = cl(v, -0.45f, 0.45f); break;
    case 5: t.cond = (uint8_t)cl(v, 0.f, StepSeq::kConds - 1); break;
    case 6: t.retrig = (uint8_t)cl(v, 0.f, 7.f); break;
    case 7: t.rate = (uint8_t)cl(v, 0.f, 3.f); break;
    case 10: case 11: case 12: case 13: t.lock[key - 10] = (int16_t)(v < 0.f ? -1 : v); break;
    case 20: case 21: case 22: case 23: t.lockV[key - 20] = v; break;
    }
}
static float StepGetT(const StepTrig &t, int key)
{
    switch (key)
    {
    case 0: return t.on ? 1.f : 0.f; case 1: return t.note; case 2: return t.vel; case 3: return t.len;
    case 4: return t.micro; case 5: return t.cond; case 6: return t.retrig; case 7: return t.rate;
    case 10: case 11: case 12: case 13: return t.lock[key - 10];
    case 20: case 21: case 22: case 23: return t.lockV[key - 20];
    }
    return 0.f;
}
API void fl_step_set(int s, int i, int key, float v)
{
    if (s >= 1 && s <= kNumSlots && i >= 0 && i < StepSeq::kSteps) StepSetT(seqs[s].s[i], key, v);
}
API float fl_step_get(int s, int i, int key)
{
    return s >= 1 && s <= kNumSlots && i >= 0 && i < StepSeq::kSteps ? StepGetT(seqs[s].s[i], key) : 0.f;
}
// any pattern's steps and settings (p 0-3; the one playing is in the tracks), as fl_step_* / fl_seq_* (keys 0 on,
// 1 length, 2 speed: set directly, no lane copy)
static StepTrig *PStep(int p, int s, int i)
{
    if (p < 0 || p >= kPatterns || s < 1 || s > kNumSlots || i < 0 || i >= StepSeq::kSteps) return nullptr;
    return p == pat.cur ? &seqs[s].s[i] : &patterns[p][s].s[i];
}
API void fl_pstep_set(int p, int s, int i, int key, float v)
{
    if (StepTrig *t = PStep(p, s, i)) StepSetT(*t, key, v);
}
API float fl_pstep_get(int p, int s, int i, int key)
{
    const StepTrig *t = PStep(p, s, i);
    return t ? StepGetT(*t, key) : 0.f;
}
API void fl_pseq_set(int p, int s, int key, float v)
{
    if (p < 0 || p >= kPatterns || s < 1 || s > kNumSlots) return;
    bool &on = p == pat.cur ? seqs[s].on : patterns[p][s].on;
    int &len = p == pat.cur ? seqs[s].len : patterns[p][s].len, &speed = p == pat.cur ? seqs[s].speed : patterns[p][s].speed;
    if (key == 0) { on = v > 0.5f; if (!on && p == pat.cur) LocksRestore(s); }
    else if (key == 1) len = v < 1.f ? 1 : v > 64.f ? 64 : (int)v;
    else if (key == 2) speed = v < 0.f ? 0 : v > 3.f ? 3 : (int)v;
}
API float fl_pseq_get(int p, int s, int key)
{
    if (p < 0 || p >= kPatterns || s < 1 || s > kNumSlots) return 0.f;
    if (p == pat.cur) return fl_seq_get(s, key);
    const StepPattern &q = patterns[p][s];
    return key == 0 ? (q.on ? 1.f : 0.f) : key == 1 ? (float)q.len : key == 2 ? (float)q.speed : 0.f;
}
// before reading the controls back for a save: the step locks and the LFOs let go, so each control is at its base
static struct { int inst = 0, code[4] = {-1, -1, -1, -1}; float base[4] = {}, val[4] = {}; } settled[kNumSlots + 1];
API void fl_settle()
{
    for (int s = 1; s <= kNumSlots; ++s)
    {
        auto &z = settled[s];
        z.inst = held[s].inst;
        for (int k = 0; k < 4; ++k)
        {
            z.code[k] = held[s].code[k]; z.base[k] = held[s].base[k];
            z.val[k] = z.code[k] >= 0 && Live(z.inst) ? LockGet(z.inst, z.code[k]) : 0.f;
        }
        LfoRelease(s, 1); LfoRelease(s, 0); LocksRestore(s);
    }
    PerfSettle();                           // the fader's controls at their bases too (the next block takes them again)
}
// after reading them: the locks back as they were (the LFOs take their controls again on the next block)
API void fl_unsettle()
{
    for (int s = 1; s <= kNumSlots; ++s)
    {
        const auto &z = settled[s];
        if (!Live(z.inst) || slots[s].inst != z.inst) continue;
        held[s].inst = z.inst;
        for (int k = 0; k < 4; ++k)
            if (z.code[k] >= 0) { held[s].code[k] = z.code[k]; held[s].base[k] = z.base[k]; LockSet(z.inst, z.code[k], z.val[k]); }
    }
}
// osc440's parameter count (fl_wave_get / fl_wave_set ids 0 .. n - 1)
API int fl_wave_params() { return WaveLane::ParamCount(); }

// the value a lock code has now on slot s's machine (for the page's lock editor)
API float fl_lock_get(int s, int code) { return s >= 1 && s <= kNumSlots && slots[s].inst ? LockGet(slots[s].inst, code) : 0.f; }

// ---- patterns: fl_pat_set (key, v): 0 pick a pattern (0-3, A-D: it plays from the next bar), 1 the same, at once,
// 2 the chain on / off (it starts from its first entry at the next bar), 3 the chain's length (1-8), 10-17 its
// entries (0-3). fl_pat_get: 0 the pattern playing, 1 the one picked (-1 none), 2 chain on, 3 its length, 4 its
// position, 5 pattern changes so far, 10-17 the entries. fl_pat_copy (from, to), fl_pat_clear (p): the playing one
// is copied from / cleared in the tracks themselves.
API void fl_pat_set(int key, float v)
{
    const int i = (int)v;
    switch (key)
    {
    case 0: if (i >= 0 && i < kPatterns) pat.next = i == pat.cur ? -1 : i; break;
    case 1: if (i >= 0 && i < kPatterns && i != pat.cur) PatternGo(i); break;
    case 2:
        pat.chainOn = v > 0.5f;
        if (pat.chainOn) { pat.chainPos = pat.chainLen - 1; pat.barsLeft = 1; pat.next = -1; }
        break;
    case 3: pat.chainLen = i < 1 ? 1 : i > kChain ? kChain : i; break;
    default:
        if (key >= 10 && key < 10 + kChain) pat.chain[key - 10] = i < 0 ? 0 : i >= kPatterns ? kPatterns - 1 : i;
        break;
    }
}
API float fl_pat_get(int key)
{
    switch (key)
    {
    case 0: return (float)pat.cur; case 1: return (float)pat.next; case 2: return pat.chainOn ? 1.f : 0.f;
    case 3: return (float)pat.chainLen; case 4: return (float)pat.chainPos; case 5: return (float)pat.changes;
    }
    return key >= 10 && key < 10 + kChain ? (float)pat.chain[key - 10] : 0.f;
}
API void fl_pat_copy(int from, int to)
{
    if (from < 0 || from >= kPatterns || to < 0 || to >= kPatterns || from == to) return;
    StepPattern tmp[kNumSlots + 1];
    for (int s = 1; s <= kNumSlots; ++s) { if (from == pat.cur) seqs[s].Save(tmp[s]); else tmp[s] = patterns[from][s]; }
    for (int s = 1; s <= kNumSlots; ++s) { if (to == pat.cur) { LocksRestore(s); seqs[s].Load(tmp[s]); } else patterns[to][s] = tmp[s]; }
}
API void fl_pat_clear(int p)
{
    if (p < 0 || p >= kPatterns) return;
    for (int s = 1; s <= kNumSlots; ++s)
    {
        if (p == pat.cur) { LocksRestore(s); seqs[s].Load(StepPattern()); }
        else patterns[p][s] = StepPattern();
    }
}

// ---- the LFOs: fl_lfo_set (s, n, key, v), slot s 1..8, LFO n 0 / 1: 0 its parameter (a lock code, -1 off), 1 shape
// (0 sine, 1 triangle, 2 saw up, 3 saw down, 4 square, 5 sample & hold, 6 smooth random), 2 rate (synced: 0-9, 1/16
// to 4 bars; free: Hz), 3 synced, 4 depth (-1..1 of the parameter's range), 5 retrig on the track's trigs, 6 phase.
// fl_lfo_get: the same, and 7 its output now (-1..1).
API void fl_lfo_set(int s, int n, int key, float v)
{
    if (s < 1 || s > kNumSlots || n < 0 || n > 1) return;
    Lfo &L = lfos[s][n];
    switch (key)
    {
    case 0: L.dest = v < 0.f ? -1 : (int)v; break;
    case 1: L.shape = v < 0.f ? 0 : v > 6.f ? 6 : (int)v; break;
    case 2: L.rate = v; break;
    case 3: L.sync = v > 0.5f; break;
    case 4: L.depth = v < -1.f ? -1.f : v > 1.f ? 1.f : v; break;
    case 5: L.retrig = v > 0.5f; break;
    case 6: L.phase = v < 0.f ? 0.f : v > 1.f ? 1.f : v; break;
    }
}
API float fl_lfo_get(int s, int n, int key)
{
    if (s < 1 || s > kNumSlots || n < 0 || n > 1) return 0.f;
    const Lfo &L = lfos[s][n];
    const float k[8] = {(float)L.dest, (float)L.shape, L.rate, L.sync ? 1.f : 0.f, L.depth, L.retrig ? 1.f : 0.f, L.phase, L.out};
    return key >= 0 && key < 8 ? k[key] : 0.f;
}

// ---- the buses: fl_bus_set (b, key, v), b 1 / 2: 2 level, 3 pan, 4 / 5 / 7 sends A / B / C, 10 / 20 the inserts'
// types, 11-13 / 21-23 their controls (as fl_slot_set's). The master compressor: fl_master_set (key, v): 0 on,
// 1 amount, 2 speed, 3 mix (the compressor insert's controls).
API void fl_bus_set(int bi, int key, float v)
{
    if (bi < 1 || bi > kBuses) return;
    Bus &b = buses[bi];
    auto u = [](float x) { return x < 0.f ? 0.f : x > 1.f ? 1.f : x; };
    switch (key)
    {
    case 2: b.level = v < 0.f ? 0.f : v; break;
    case 3: b.pan = v < -1.f ? -1.f : v > 1.f ? 1.f : v; break;
    case 4: case 5: b.send[key - 4] = u(v); break;
    case 7: b.send[2] = u(v); break;
    case 10: case 20: b.ins[key / 10 - 1].SetType((int)v); break;
    case 11: case 12: case 13: b.ins[0].p[key - 11] = v; break;
    case 21: case 22: case 23: b.ins[1].p[key - 21] = v; break;
    }
}
API float fl_bus_get(int bi, int key)
{
    if (bi < 1 || bi > kBuses) return 0.f;
    const Bus &b = buses[bi];
    switch (key)
    {
    case 2: return b.level; case 3: return b.pan; case 4: case 5: return b.send[key - 4]; case 7: return b.send[2];
    case 10: case 20: return (float)b.ins[key / 10 - 1].type;
    case 11: case 12: case 13: return b.ins[0].p[key - 11];
    case 21: case 22: case 23: return b.ins[1].p[key - 21];
    }
    return 0.f;
}
API void fl_master_set(int key, float v)
{
    if (key == 0) mst.on = v > 0.5f;
    else if (key >= 1 && key <= 3) mst.comp.p[key - 1] = v;
}
API float fl_master_get(int key) { return key == 0 ? (mst.on ? 1.f : 0.f) : key >= 1 && key <= 3 ? mst.comp.p[key - 1] : 0.f; }

