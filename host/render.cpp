// Host test: renders Pyoko's engine (core/) to a WAV file and times it, at 44.1 kHz like the Pi 4 kernel.
//   render out.wav [seconds] [lofi | SCENE]
// "lofi" or a scene's number (scenes.h: 0 Lofi hip hop, 1 Boom bap, ...) starts from that scene; without it, the
// engine's defaults.
#include "engine.h"
#include "project.h"
#include "wavload.h"
#include "scenes.h"
#include "synth/sst_filter.h"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <atomic>
#include <thread>

static std::vector<float> g_ram(1 << 22);   // 95 s of sample memory at 44.1 kHz
extern "C" float *pyoko_sample_ram(int *frames) { *frames = (int)g_ram.size(); return g_ram.data(); }

static void put32(FILE *f, uint32_t v) { fwrite(&v, 4, 1, f); }
static void put16(FILE *f, uint16_t v) { fwrite(&v, 2, 1, f); }

// MC=1: the cores as the Pi 4 kernel runs them (threads here): thread 1 renders osc440 A, thread 2 osc440 B, thread
// 3 the master (sends, limit, Vinyl Sim) one block behind; this one the sequencing, the third job and the mix. The
// output must be the one-core output, one block later.
static std::atomic<unsigned> g_block{0}, g_done[4];
static std::atomic<int> g_mk{-1};
static std::atomic<bool> g_quit{false};
static void Core(int n)
{
    unsigned seen = 0;            // the blocks count up from 0: a thread that starts late still takes block 1
    while (!g_quit.load())
    {
        unsigned b = g_block.load(std::memory_order_acquire);
        if (b == seen) continue;
        seen = b;
        if (n < 3) fl_render_job(n - 1);
        else if (g_mk.load() >= 0) fl_render_master(g_mk.load());
        g_done[n].store(b, std::memory_order_release);
    }
}
static void RenderMC()
{
    fl_render_begin();
    const unsigned b = g_block.load() + 1;
    g_block.store(b, std::memory_order_release);
    fl_render_job(2);
    while (g_done[1].load(std::memory_order_acquire) != b || g_done[2].load(std::memory_order_acquire) != b) {}
    fl_render_end();
    while (g_done[3].load(std::memory_order_acquire) != b) {}   // the master of the block before: now in fl_left
    g_mk.store(fl_render_last());
}

// MIDITEST=n: a scripted MIDI byte stream at set times, the checks printed at the end
static int s_midiNext = 0;
static void MidiBytes(std::initializer_list<int> b) { for (int x : b) fl_midi_byte(x); }
static void MidiTestTick(int test, double t, int sr)
{
    struct Ev { double t; int b[3]; int n; };
    static const Ev kNotes[] = {      // 1: track 1 (osc440): a held note, released; track 6 (bass) mono legato; drums GM
        {0.10, {0x90, 57, 100}, 3}, {0.60, {0x80, 57, 0}, 3},
        {1.20, {0xb0, 74, 30}, 3},                                  // cutoff down on the edited track
        {1.50, {0xc0, 1, 0}, 2},                                     // pattern B at the next bar
    };
    if (test == 1)
    {
        for (; s_midiNext < (int)(sizeof kNotes / sizeof *kNotes) && kNotes[s_midiNext].t <= t; s_midiNext++)
            for (int i = 0; i < kNotes[s_midiNext].n; i++) fl_midi_byte(kNotes[s_midiNext].b[i]);
        return;
    }
    if (test == 2)                    // the bass on track 6: 40 held, 47 over it, 47 up (back to 40), 40 up
    {
        static int k = 0;
        const double T[] = {0.1, 0.5, 0.9, 1.3};
        if (k < 4 && t >= T[k])
        {
            if (k == 0) MidiBytes({0x90, 40, 110}); else if (k == 1) MidiBytes({0x90, 47, 110});
            else if (k == 2) MidiBytes({0x80, 47, 0}); else MidiBytes({0x90, 40, 0});   // (a note on at 0 is a note off)
            k++;
        }
        return;
    }
    if (test == 3)                    // MIDI clock at 100 BPM from 0.5 s, Start; Stop at 3 s, Continue at 4 s
    {
        static double next = 0.5; static bool started = false, stopped = false, cont = false;
        if (t >= 3.0 && !stopped) { MidiBytes({0xfc}); stopped = true; }
        if (t >= 4.0 && !cont) { MidiBytes({0xfb}); cont = true; }
        while (t >= next) { if (!started) { MidiBytes({0xfa}); started = true; } MidiBytes({0xf8}); next += 60.0 / (100.0 * 24.0); }
        return;
    }
    if (test == 4)                    // running status, a clock byte inside a message, a sysex in between: drums on track 3
    {
        static int k = 0;
        if (k == 0 && t >= 0.1) { MidiBytes({0x99, 36, 120, 42, 0xf8, 90, 0xf0, 1, 2, 3, 0xf7, 0x99, 38, 100}); k = 1; }
        return;
    }
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "pyoko.wav";
    const double secs = argc > 2 ? atof(argv[2]) : 16.0;
    const int sr = 44100;   // core/config/audio_config.h
    fl_init((float)sr);
    if (argc > 3 && !strcmp(argv[3], "lofi")) pyoko_scene_lofi();
    else if (argc > 3) { pyoko_scene_load(atoi(argv[3])); printf("scene: %s\n", pyoko_scene_name(atoi(argv[3]))); }

    // every scene loaded 3 times: the filters must keep their pool units (fl_reset makes none)
    if (getenv("POOLTEST"))
    {
        int before = synth::SstFilter::pool_used();
        for (int k = 0; k < 3; ++k) for (int i = 0; i < pyoko_scene_count(); ++i) pyoko_scene_load(i);
        printf("filter units: %d of %d, %d after 21 scene loads; quads %d of %d\n", before, synth::SstFilter::pool_size(), synth::SstFilter::pool_used(), synth::SstQuad::pool_used(), synth::SstQuad::pool_size());
        if (argc > 3 && strcmp(argv[3], "lofi")) pyoko_scene_load(atoi(argv[3])); else if (argc > 3) pyoko_scene_lofi();
    }
    if (getenv("OSC2DARK")) { fl_wave_sel(1); fl_wave_set(7, 40.f); fl_wave_set(8, 0.5f); fl_wave_sel(0); }
    if (getenv("MODAL"))      // track 7 on: MODAL=model (0 modal, 1 string, 2 strings)
    {
        fl_trk_set(7, 0, 1.f); fl_trk_set(7, 40, (float)atoi(getenv("MODAL")));
        if (getenv("MODALSOLO"))
        {
            for (int w = 0; w < 2; ++w) { fl_wave_sel(w); fl_wave_cfg(4, 1.f); }
            fl_wave_sel(0);
            for (int s = 0; s < 2; ++s) { fl_smp_sel(s); fl_smp_set(10, 0.f); }
            fl_smp_sel(0); fl_trk_set(3, 0, 0.f); fl_trk_set(6, 0, 0.f); fl_vin_set(0, 0.f); fl_mod_set(3, 0, 0.f);
        }
        if (getenv("MODALBOW")) { fl_trk_set(7, 42, 0.7f); fl_trk_set(7, 47, 0.2f); fl_trk_set(7, 41, 0.8f); fl_trk_set(7, 55, 3.f); }
    }
    if (getenv("BEADS"))      // Beads (track 8) on: BEADS=input (0 mix, 1-7 a track, 8 external: a test tone), its lane seeding
    {
        fl_mod_set(3, 0, 1.f); fl_mod_set(3, 12, (float)atoi(getenv("BEADS"))); fl_mod_set(3, 11, 3.f);
        fl_mod_set(3, 14, 16.f); fl_mod_set(3, 15, 5.f); fl_mod_set(3, 7, 0.7f); fl_mod_set(3, 8, 0.5f);
        fl_mod_set(3, 2, 0.4f); fl_mod_set(3, 1, 0.6f);
    }
    if (getenv("TONV"))       // slots, inserts, sends: the dub chord into the delay and reverb, a second drum machine in
    {                         // slot 7, the drums compressed, the bass driven
        fl_slot_set(1, 5, 0.45f); fl_slot_set(1, 4, 0.3f);
        fl_send_set(1, 0, 3.f); fl_send_set(1, 1, 0.55f);
        fl_slot_set(3, 10, 5.f); fl_slot_set(3, 11, 0.6f);
        fl_slot_set(6, 10, 1.f); fl_slot_set(6, 11, 0.4f);
        fl_slot_set(7, 0, 3.f);   // slot 7: drums (the free drum machine, B)
        fl_drum_sel(1);
        for (int v = 0; v < 4; ++v) fl_drum_set(v, 6, 0.f);
        fl_drum_set(1, 6, 1.f); fl_drum_set(1, 7, 16.f); fl_drum_set(1, 8, 3.f); fl_drum_set(1, 9, 2.f); fl_drum_set(1, 0, 1.f);
        fl_drum_sel(0);
        fl_trk_set(9, 0, 1.f); fl_trk_set(9, 1, 0.6f);
        fl_slot_set(7, 10, 2.f); fl_slot_set(7, 20, 3.f); fl_slot_set(7, 21, 0.5f); fl_slot_set(7, 23, 1.f);
        fl_slot_set(7, 3, 0.5f); fl_slot_set(7, 5, 0.3f);
        printf("slot 7 plays instance %d\n", (int)fl_slot_get(7, 1));
    }
    if (getenv("BUSTEST"))    // the drums and both samplers on bus 1, compressed, with some chorus; the master compressor
    {
        for (int s : {2, 3, 4}) fl_slot_set(s, 6, 1.f);
        fl_bus_set(1, 10, 5.f); fl_bus_set(1, 11, 0.6f); fl_bus_set(1, 7, 0.3f);
        fl_master_set(0, 1.f); fl_master_set(1, 0.35f);
    }
    if (getenv("MULTI"))      // sampler A in KEYS on the e-piano multisample: MULTI=sequencer (0 lane, 1 Marbles, 2 shift
    {                         // register, 3 steps), the chord's tones up and down
        int q = atoi(getenv("MULTI"));
        fl_smp_sel(0); fl_smp_demo_kind(2); fl_smp_set(10, 1.f); fl_smp_set(35, 2.f); fl_smp_set(36, 3.f);
        fl_smp_set(11, 16.f); fl_smp_set(12, 5.f); fl_smp_set(13, 0.f); fl_smp_set(3, 0.9f);
        fl_trk_set(2, 0, 1.f); fl_trk_set(2, 12, 120.f); fl_trk_set(2, 13, 120.f);
        if (q < 3) fl_smp_set(20, (float)q);
        else { fl_seq_set(2, 0, 1.f); fl_seq_clear(2); for (int i = 0; i < 16; i += 3) fl_step_set(2, i, 0, 1.f), fl_step_set(2, i, 1, (float)(i % 2 ? 12 : 0)), fl_step_set(2, i, 2, i % 6 ? 0.5f : 0.9f); }
    }
    if (getenv("BEADSQ")) fl_mod_set(3, 10, (float)atoi(getenv("BEADSQ")));   // Beads' quality: 0 dirty tape .. 3 digital
    if (getenv("BEADSSILENT")) { for (int s = 1; s <= 8; ++s) fl_slot_set(s, 8, 1.f); fl_vin_set(0, 0.f); }   // every track muted, no Vinyl Sim: Beads' noise alone
    if (getenv("BEADSHISS")) fl_mod_set(3, 17, (float)atof(getenv("BEADSHISS")));   // its codec hiss, 0..4
    if (getenv("BEADSDRY")) fl_mod_set(3, 7, 0.f);                            // its dry signal only (the codec heard)
    if (getenv("OSC2OFF")) { fl_wave_sel(1); fl_wave_cfg(4, 1.f); fl_wave_sel(0); }
    if (getenv("BASSOPEN")) { fl_trk_set(6, 12, 135.f); fl_trk_set(6, 14, 0.f); fl_trk_set(6, 18, 0.f); }
    const bool noteTest = getenv("NOTETEST") != nullptr;
    const int perfTest = getenv("PERFTEST") ? atoi(getenv("PERFTEST")) : 0;
    const int midiTest = getenv("MIDITEST") ? atoi(getenv("MIDITEST")) : 0;
    if (midiTest == 2 || midiTest == 4) { fl_midi_set(4, midiTest == 2 ? 6.f : 3.f); fl_trk_set(midiTest == 2 ? 6 : 3, 0, 1.f); }   // the edited track, on
    if (midiTest == 3) { fl_midi_set(1, 1.f); }
    if (midiTest && midiTest != 3)    // the tracks' own sequencers quiet: only the MIDI notes play
    {
        for (int l = 0; l < 2; ++l) { fl_wave_sel(l); fl_wave_cfg(0, 0.f); fl_wave_euclid(16, 0, 0); }
        fl_wave_sel(0);
        for (int t : {3, 6, 9, 10}) fl_trk_set(t, 2, 0.f);
        for (int t : {6, 10}) fl_trk_set(t, 31, 0.f);
        fl_trk_set(7, 2, 0.f); fl_trk_set(7, 59, 0.f);
        for (int m = 0; m < 2; ++m) { fl_drum_sel(m); for (int v = 0; v < 4; ++v) fl_drum_set(v, 8, 0.f); fl_smp_sel(m); fl_smp_set(12, 0.f); fl_smp_set(20, 0.f); }
        fl_drum_sel(0); fl_smp_sel(0);
        for (int s = 1; s <= 8; ++s) fl_seq_set(s, 0, 0.f);
        fl_mod_set(3, 0, 0.f);
    }
    if (noteTest)
    {
        for (int w = 0; w < 2; ++w) { fl_wave_sel(w); fl_wave_cfg(4, 1.f); }
        fl_wave_sel(0);
        for (int s = 0; s < 2; ++s) { fl_smp_sel(s); fl_smp_set(10, 0.f); }
        fl_trk_set(3, 0, 0.f); fl_trk_set(6, 0, 0.f); fl_vin_set(0, 0.f); fl_mod_set(3, 0, 0.f);
        for (int s = 1; s <= 8; ++s) { if (s != 2) fl_slot_set(s, 2, 0.f); for (int k : {4, 5, 7}) fl_slot_set(s, k, 0.f); }
        fl_smp_sel(0); fl_smp_demo_kind(2); fl_smp_set(36, 3.f); fl_smp_set(2, 0.f); fl_smp_set(14, 0.f); fl_trk_set(2, 12, 135.f); fl_trk_set(2, 13, 135.f);
    }
    if (getenv("RELOADSCENE") && argc > 3) { fl_reset(); pyoko_scene_load(atoi(argv[3])); }   // the control for PROJLOAD
    // WAVLOAD=file: a WAV into sampler A through the streaming loader (in 1000-byte pieces, as an SD card might
    // deliver them); WAVDUMP=file: then its memory as raw float32, for checking
    if (const char *f = getenv("WAVLOAD"))
    {
        fl_smp_sel(0); fl_smp_loaded(0);
        FILE *i = fopen(f, "rb");
        pyoko_wav_begin(fl_smp_ram(), fl_smp_cap(), (float)sr);
        uint8_t piece[1000];
        bool ok = i != nullptr;
        for (size_t n; ok && (n = fread(piece, 1, sizeof piece, i)) > 0;) ok = pyoko_wav_feed(piece, (int)n);
        if (i) fclose(i);
        const int frames = pyoko_wav_end();
        int rate, ch, bits, src, cut;
        pyoko_wav_info(&rate, &ch, &bits, &src, &cut);
        if (frames > 0) { fl_smp_loaded(frames); fl_smp_set(0, 0.f); fl_smp_set(1, 1.f); }
        printf("wav %s: %s, %d Hz %d ch %d bit, %d frames -> %d%s\n", f, frames > 0 ? "ok" : pyoko_wav_error(), rate, ch, bits, src, frames, cut ? " (cut short)" : "");
        if (const char *o = getenv("WAVDUMP")) { FILE *d = fopen(o, "wb"); if (frames > 0) fwrite(fl_smp_ram(), 4, (size_t)frames, d); fclose(d); }
    }
    // PROJSAVE=file: the state now (the scene and switches above) saved as a project; PROJLOAD=file: one loaded instead
    if (const char *f = getenv("PROJLOAD"))
    {
        FILE *i = fopen(f, "rb");
        pyoko_proj_load_begin();
        const int piece = getenv("PROJPIECE") ? atoi(getenv("PROJPIECE")) : pyoko_proj_buf_size();
        bool ok = true;
        for (size_t n; i && (n = fread(pyoko_proj_buf(), 1, (size_t)piece, i)) > 0;) ok = pyoko_proj_load_feed((int)n) && ok;
        if (i) fclose(i);
        printf("loaded %s: %s, names '%s' '%s'\n", f, ok && pyoko_proj_load_end() ? "ok" : "FAILED", pyoko_proj_name(0), pyoko_proj_name(1));
    }
    if (getenv("SAVEMID")) for (int b = 0; b < (int)(2.0 * sr / FL_BLOCK); ++b) fl_render();
    if (const char *f = getenv("PROJSAVE"))
    {
        FILE *o = fopen(f, "wb");
        strcpy(pyoko_proj_name(0), "test"); strcpy(pyoko_proj_name(1), "sample a");
        pyoko_proj_save_begin();
        long total = 0;
        for (int n; (n = pyoko_proj_save_next()) > 0;) { fwrite(pyoko_proj_buf(), 1, (size_t)n, o); total += n; }
        fclose(o);
        printf("saved %s: %ld bytes\n", f, total);
    }
    if (const char *so = getenv("SOLO")) for (int s = 1; s <= 8; ++s) if (s != atoi(so)) { fl_slot_set(s, 2, 0.f); for (int k : {4, 5, 7}) fl_slot_set(s, k, 0.f); }
    const long frames = (long)(secs * sr);
    std::vector<int16_t> pcm;
    pcm.reserve(frames * 2 + 64);
    double peak = 0, sum = 0;
    long nonFinite = 0;
    auto t0 = std::chrono::steady_clock::now();
    const int mc = getenv("MC") ? atoi(getenv("MC")) : 0;
    std::vector<std::thread> workers;
    if (mc) for (int i = 1; i <= 3; ++i) workers.emplace_back(Core, i);
    const bool ext = getenv("BEADS") && atoi(getenv("BEADS")) == 8;
    for (long n = 0; n < frames; n += FL_BLOCK)
    {
        if (ext)        // the external input: a plucked 220 Hz saw every half second
            for (int i = 0; i < FL_BLOCK; ++i)
            {
                long k = n + i, t = k % (long)(sr / 2);
                float s = (float)(2.0 * fmod(k * 220.0 / sr, 1.0) - 1.0) * 0.3f * expf(-t / (0.08f * sr));
                fl_in_left()[i] = fl_in_right()[i] = s;
            }
        if (noteTest && n % (long)(0.5 * sr) < FL_BLOCK)   // NOTETEST: sampler A alone, a note every 0.5 s
        {
            static const int N[] = {36, 38, 45, 50, 57, 64, 69, 74, 69, 57};
            long k = n / (long)(0.5 * sr);
            if (k < 10) fl_smp_note(N[k], k < 8 ? 0.4f : 0.9f);
        }
        if (midiTest) MidiTestTick(midiTest, (double)n / sr, sr);
        if (perfTest == 1)            // the fader: 0 -> 1 over 2 s, held, the cutoff knob moved at 3 s, back to 0 at 4 s
        {
            const double t = (double)n / sr;
            fl_perf_set(-1, 0, 0, t < 2.0 ? (float)(t / 2.0) : t < 4.0 ? 1.f : 0.f);
            static int mark = 0;
            const double at[] = {0.0, 1.0, 2.5, 3.5, 4.5};
            if (mark < 5 && t >= at[mark])
            {
                if (mark == 3) {}
                fl_wave_sel(0);
                printf("  t %.1f s: fader %.2f, track 1 cutoff %.2f, reverb send %.2f\n", t, fl_perf_get(-1, 0, 0), fl_wave_get(2), fl_slot_get(1, 4));
                mark++;
            }
            if (t >= 3.0 && t < 3.0 + 32.0 / sr) { fl_wave_sel(0); fl_wave_set(2, 120.f); printf("  t 3.0 s: the cutoff knob turned to 120\n"); }
        }
        if (perfTest == 2 || perfTest == 3)   // track 1 muted 1-2 s (3: never), its sends off
        {
            const double t = (double)n / sr;
            for (int k : {4, 5, 7}) fl_slot_set(1, k, 0.f);
            if (perfTest == 2) fl_slot_set(1, 8, t >= 1.0 && t < 2.0 ? 1.f : 0.f);
        }
        if (mc) RenderMC(); else fl_render();
        const float *l = fl_left(), *r = fl_right();
        for (int i = 0; i < FL_BLOCK; ++i)
        {
            if (!std::isfinite(l[i]) || !std::isfinite(r[i])) nonFinite++;
            peak = std::fmax(peak, std::fmax(std::fabs(l[i]), std::fabs(r[i])));
            sum += l[i] * l[i];
            pcm.push_back((int16_t)std::lrint(std::fmax(-1.f, std::fmin(1.f, l[i])) * 32767.f));
            pcm.push_back((int16_t)std::lrint(std::fmax(-1.f, std::fmin(1.f, r[i])) * 32767.f));
        }
    }
    g_quit.store(true);
    for (std::thread &t : workers) t.join();
    double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (midiTest)
        for (int s = 1; s <= 8; ++s) printf("  slot %d: inst %g level %g, on %g\n", s, fl_slot_get(s, 1), fl_slot_get(s, 2), s == 3 ? fl_trk_get(3, 0) : s == 6 ? fl_trk_get(6, 0) : -1.f);
    if (midiTest)
        printf("midi: %g messages, last note %g, clock %g BPM (song %g BPM), bar %d step %d, pattern %g, osc A cutoff %g, edited track %g\n",
               fl_midi_get(6), fl_midi_get(5), fl_midi_get(8), fl_get(4), fl_bar(), fl_step(), fl_pat_get(0), (fl_wave_sel(0), fl_wave_get(2)), fl_midi_get(4));
    printf("rendered %.1f s in %.2f s (%.1fx realtime), peak %.3f, rms %.4f, non-finite %ld\n",
           frames / (double)sr, el, frames / (double)sr / el, peak, std::sqrt(sum / frames), nonFinite);

    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return 1; }
    uint32_t bytes = (uint32_t)pcm.size() * 2;
    fwrite("RIFF", 1, 4, f); put32(f, 36 + bytes); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 2); put32(f, sr); put32(f, sr * 4);
    put16(f, 4); put16(f, 16); fwrite("data", 1, 4, f); put32(f, bytes);
    fwrite(pcm.data(), 2, pcm.size(), f);
    fclose(f);
    return nonFinite > 0;
}
