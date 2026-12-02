// scenes.cpp - see scenes.h
#include "scenes.h"
#include "engine.h"
#include "presets.generated.h"
#include "chords.h"

#include <cstring>

int pyoko_preset_count() { return kNumPresets; }

const char *pyoko_preset_group(int i) { return i >= 0 && i < kNumPresets ? kPresets[i].group : ""; }
const char *pyoko_preset_name(int i) { return i >= 0 && i < kNumPresets ? kPresets[i].name : ""; }

int pyoko_preset_find(const char *group, const char *name)
{
    for (int i = 0; i < kNumPresets; ++i)
        if (!strcmp(kPresets[i].group, group) && !strcmp(kPresets[i].name, name)) return i;
    return -1;
}

static int s_lanePreset[2] = {-1, -1};
int pyoko_lane_preset(int lane) { return s_lanePreset[lane & 1]; }
void pyoko_lane_preset_mark(int lane, int i) { s_lanePreset[lane & 1] = i; }

void pyoko_load_preset_lane(int lane, int i)
{
    s_lanePreset[lane & 1] = i;
    fl_wave_sel(lane);
    pyoko_load_preset(i);
    fl_wave_sel(0);
}

void pyoko_load_preset(int i)
{
    if (i < 0 || i >= kNumPresets) return;
    const PyokoPreset &p = kPresets[i];
    float *w = fl_wbuf();
    int n = p.count > 256 ? 256 : p.count;
    for (int k = 0; k < 2 * n; ++k) w[k] = p.pairs[k];
    fl_wave_preset(n);
}

void pyoko_scene_lofi()
{
    fl_reset();
    s_lanePreset[0] = s_lanePreset[1] = -1;   // osc440's defaults until a preset is loaded
    fl_set(4, 78.f);                          // tempo
    fl_set(7, (62.f - 50.f) / 50.f);          // swing 62%
    // track 1: the e-piano on the 9th chords, Euclid, 3 hits a bar
    pyoko_load_preset_lane(0, pyoko_preset_find("bedroom_pop", "e-piano"));
    fl_wave_cfg(0, 0);                        // Euclid, chords
    fl_wave_cfg(5, 1);                        // Fmaj9 Em9 Dm9 Cmaj9
    fl_wave_cfg(4, 0);                        // the lane on
    fl_wave_cfg(1, 0);                        // octave
    fl_wave_euclid(16, 3, 0);
    fl_wave_cfg(2, 6.f);                      // gate, 16ths
    fl_wave_cfg(3, 4.f);                      // volume, dB
    fl_wave_set(20, 17.f); fl_wave_set(21, 5.f);                          // Cytomic SVF LP into the Huovilainen 2010 ladder
    fl_wave_set(2, 100.f); fl_wave_set(3, 0.1f); fl_wave_set(6, 6.f);     // filter 1: cutoff, resonance, env 1
    fl_wave_set(7, 86.f); fl_wave_set(8, 0.12f); fl_wave_set(11, 12.f); fl_wave_set(9, 1.2f);   // filter 2, drive
    fl_wave_set(12, 0.f);                     // series
    // track 2: the demo break, every 16th, slower and darker
    fl_smp_demo();
    fl_smp_set(10, 1.f);                      // on
    fl_smp_set(20, 0.f);                      // Euclid
    fl_smp_set(6, 1.f); fl_smp_set(16, 1.f);  // slice, auto
    fl_smp_set(15, 0.f);                      // varispeed
    fl_smp_set(8, 0.f);                       // step order
    fl_smp_set(2, -3.f);                      // pitch
    fl_smp_set(3, 0.45f);                     // level
    fl_smp_set(11, 16.f); fl_smp_set(12, 16.f); fl_smp_set(13, 0.f);   // steps, hits, rotate
    // FX: Beads bypassed
    fl_mod_set(3, 0, 0.f);
    // the Vinyl Sim's noise and wow; -8 dB in, -5 dB out: hardly any clipping
    fl_vin_set(6, 0.f); fl_vin_set(1, 64.f); fl_vin_set(2, 48.f); fl_vin_set(3, 40.f);
    fl_vin_set(4, -8.f); fl_vin_set(5, -5.f); fl_vin_set(0, 1.f);
    // the e-piano into a dark room
    fl_slot_set(1, 4, 0.22f); fl_send_set(0, 0, 0.55f); fl_send_set(0, 1, 0.35f);
}

// ---------------------------------------------------------------- the other scenes
namespace {
float Swing(float pct) { return (pct - 50.f) / 50.f; }
// an osc440 track: preset, style (0 chords, 1 arp, 2 bass, 3 shift register, 4 Marbles), its lane, gate, volume
void Osc(int lane, const char *group, const char *name, int mode, int oct, int steps, int hits, int rot, float gate, float volDb)
{
    pyoko_load_preset_lane(lane, pyoko_preset_find(group, name));
    fl_wave_sel(lane);
    fl_wave_cfg(0, (float)mode); fl_wave_cfg(1, (float)oct); fl_wave_euclid(steps, hits, rot);
    fl_wave_cfg(2, gate); fl_wave_cfg(3, volDb); fl_wave_cfg(4, 0.f);
    fl_wave_sel(0);
}
// its two filters in the voice: models, cutoffs, resonances, env 1 amounts, drive, routing
void OscVcf(int lane, int m1, int m2, float c1, float r1, float e1, float c2, float r2, float e2, float drive, bool par)
{
    fl_wave_sel(lane);
    fl_wave_set(20, (float)m1); fl_wave_set(21, (float)m2);
    fl_wave_set(2, c1); fl_wave_set(3, r1); fl_wave_set(6, e1);
    fl_wave_set(7, c2); fl_wave_set(8, r2); fl_wave_set(11, e2); fl_wave_set(9, drive);
    fl_wave_set(12, par ? 1.f : 0.f);
    fl_wave_sel(0);
}
// a VCF track (2, 3, 4, 6)
void Vcf(int t, int m1, int m2, float c1, float r1, float c2, float r2, float envSt, float envMs, float drive, bool par)
{
    fl_trk_set(t, 10, (float)m1); fl_trk_set(t, 11, (float)m2);
    fl_trk_set(t, 12, c1); fl_trk_set(t, 14, r1); fl_trk_set(t, 13, c2); fl_trk_set(t, 15, r2);
    fl_trk_set(t, 18, envSt); fl_trk_set(t, 19, envMs); fl_trk_set(t, 17, drive); fl_trk_set(t, 16, par ? 1.f : 0.f);
}
// a drum voice: model, note, tone, decay, extra, level, pattern
void Drum(int v, int model, float note, float tone, float decay, float extra, float level, int steps, int hits, int rot)
{
    const float k[10] = {(float)model, note, tone, decay, extra, level, 1.f, (float)steps, (float)hits, (float)rot};
    for (int i = 0; i < 10; ++i) fl_drum_set(v, i, k[i]);
}
void DrumOff(int v) { fl_drum_set(v, 6, 0.f); }
// the bass: wave, sub, glide, attack, decay, sustain, release, gate, octave, pattern, lane
void Bass(float wave, float sub, float glide, float a, float d, float s, float r, float gate, int oct, int pattern,
          int steps, int hits, int rot)
{
    const float k[13] = {wave, sub, glide, a, d, s, r, gate, (float)oct, (float)pattern, (float)steps, (float)hits, (float)rot};
    for (int i = 0; i < 13; ++i) fl_trk_set(6, 20 + i, k[i]);
    fl_trk_set(6, 0, 1.f);
}
// the samplers: demo (0 break, 1 mallet notes), pitch, varispeed or keep time, level, lane
void Smp(int which, int demo, float pitch, bool vari, float level, int steps, int hits, int rot)
{
    fl_smp_sel(which);
    fl_smp_demo_kind(demo);
    fl_smp_set(10, 1.f); fl_smp_set(6, 1.f); fl_smp_set(16, 1.f); fl_smp_set(15, vari ? 0.f : 1.f);
    fl_smp_set(8, 0.f); fl_smp_set(2, pitch); fl_smp_set(3, level);
    fl_smp_set(11, (float)steps); fl_smp_set(12, (float)hits); fl_smp_set(13, (float)rot);
    fl_smp_sel(0);
}
void Beads(float time, float size, float density, float feedback, float wet, float reverb)
{
    fl_mod_set(3, 1, time); fl_mod_set(3, 2, size); fl_mod_set(3, 5, density); fl_mod_set(3, 6, feedback);
    fl_mod_set(3, 7, wet); fl_mod_set(3, 8, reverb); fl_mod_set(3, 0, 1.f);
}
void Vinyl(bool on, int comp, int noise, int wow, float in, float out)
{
    fl_vin_set(6, 0.f); fl_vin_set(1, (float)comp); fl_vin_set(2, (float)noise); fl_vin_set(3, (float)wow);
    fl_vin_set(4, in); fl_vin_set(5, out); fl_vin_set(0, on ? 1.f : 0.f);
}
// track 7, the modal voice (Elements): model (0 modal, 1 string, 2 strings), exciter (contour, bow, blow, strike,
// mallet, strike timbre), resonator (geometry, brightness, damping, position, space), its lane, gate, octave, pattern
void Modal(int model, float contour, float bow, float blow, float strike, float mallet, float strikeTimbre,
           float geometry, float brightness, float damping, float position, float space,
           int steps, int hits, int rot, float gate, int oct, int pattern, float level)
{
    const float k[] = {(float)model, contour, bow, 0.5f, blow, 0.5f, 0.5f, strike, mallet, strikeTimbre,
                       geometry, brightness, damping, position, space, gate, (float)oct, (float)pattern,
                       (float)steps, (float)hits, (float)rot};
    for (int i = 0; i < 21; ++i) fl_trk_set(7, 40 + i, k[i]);
    fl_trk_set(7, 1, level); fl_trk_set(7, 0, 1.f);
}
// a track's (slot's) insert: k 0 / 1, type (Insert::Type), its three controls
void Ins(int s, int k, int type, float a, float b, float c)
{
    fl_slot_set(s, 10 + 10 * k, (float)type);
    fl_slot_set(s, 11 + 10 * k, a); fl_slot_set(s, 12 + 10 * k, b); fl_slot_set(s, 13 + 10 * k, c);
}
// a track's sends: A the reverb, B the delay
void Sends(int s, float rev, float dly) { fl_slot_set(s, 4, rev); fl_slot_set(s, 5, dly); }
// the send effects: reverb size, tone, return; delay time (16ths), feedback, tone, return
void SendFx(float size, float tone, float rret, float time, float fb, float dtone, float dret)
{
    fl_send_set(0, 0, size); fl_send_set(0, 1, tone); fl_send_set(0, 2, rret);
    fl_send_set(1, 0, time); fl_send_set(1, 1, fb); fl_send_set(1, 2, dtone); fl_send_set(1, 3, dret);
}
void Start(float bpm, float swingPct, int prog)
{
    fl_reset();
    s_lanePreset[0] = s_lanePreset[1] = -1;
    fl_set(4, bpm); fl_set(7, Swing(swingPct));
    fl_wave_cfg(5, (float)prog);
    fl_trk_set(2, 0, 0.f);                  // the scene turns on what it uses
    fl_wave_sel(0); fl_wave_cfg(4, 1.f);
    fl_mod_set(3, 0, 0.f);                  // Beads too
}

// 90 BPM, swung: an analog kit (kick on 1, the and of 2, the and of 3; snare on 2 and 4), the e-piano on jazzy
// 9th chords, the mallet sample chopped by the shift register, a round bass under the kick
void BoomBap()
{
    Start(90.f, 58.f, chords::kBoomBap);
    Osc(0, "bedroom_pop", "e-piano", 0, 0, 16, 2, 0, 7.f, 1.f);
    OscVcf(0, 17, 5, 96.f, 0.1f, 6.f, 90.f, 0.1f, 8.f, 1.1f, false);
    fl_trk_set(3, 0, 1.f); fl_trk_set(3, 1, 0.9f);
    Drum(0, 0, 33.f, 0.4f, 0.55f, 0.25f, 1.f, 16, 3, 0);
    Drum(1, 0, 52.f, 0.55f, 0.5f, 0.75f, 0.75f, 16, 2, 4);
    Drum(2, 0, 68.f, 0.6f, 0.15f, 0.55f, 0.3f, 16, 8, 0);
    DrumOff(3);
    Vcf(3, 17, 5, 120.f, 0.f, 135.f, 0.f, 0.f, 200.f, 1.f, false);
    Bass(0.15f, 0.5f, 0.f, 3.f, 380.f, 0.35f, 80.f, 2.5f, 1, 0, 16, 3, 0);
    Vcf(6, 17, 5, 66.f, 0.15f, 135.f, 0.f, 12.f, 140.f, 1.f, false);
    Smp(1, 1, 0.f, false, 0.35f, 16, 5, 2);
    fl_trk_set(4, 2, 2.f);                  // the mallet chops on the shift register
    fl_mod_set(0, 0, 8.f); fl_mod_set(0, 1, 0.1f); fl_mod_set(0, 4, 0.f);
    Vcf(4, 17, 5, 105.f, 0.1f, 135.f, 0.f, 0.f, 200.f, 1.f, false);
    Vinyl(true, 70, 40, 25, -12.f, -5.f);
    Ins(3, 0, 5, 0.45f, 0.35f, 1.f);        // the kit compressed
    Sends(1, 0.2f, 0.f); Sends(4, 0.15f, 0.2f);
    SendFx(0.5f, 0.4f, 0.6f, 3.f, 0.35f, 0.45f, 0.5f);
    // the kit and the bass on bus 1, glued by a slow compressor
    fl_slot_set(3, 6, 1.f); fl_slot_set(6, 6, 1.f);
    fl_bus_set(1, 10, 5.f); fl_bus_set(1, 11, 0.3f); fl_bus_set(1, 12, 0.25f); fl_bus_set(1, 13, 1.f);
}

// 122 BPM: four on the floor, a synthetic clap on 2 and 4, open hats on the off-beats, supersaw chord stabs on the
// off-beats through a low pass with an envelope, the bass in octaves on the off-beats
void DeepHouse()
{
    Start(122.f, 54.f, chords::kHouse);
    Osc(0, "supersaw_ring_house", "chords", 0, 0, 16, 3, 2, 0.8f, -5.f);
    OscVcf(0, 17, 5, 88.f, 0.25f, 30.f, 135.f, 0.f, 0.f, 1.f, false);
    fl_trk_set(3, 0, 1.f); fl_trk_set(3, 1, 0.6f);
    Drum(0, 0, 34.f, 0.5f, 0.45f, 0.35f, 1.f, 16, 4, 0);
    Drum(1, 1, 60.f, 0.7f, 0.35f, 0.85f, 0.6f, 16, 2, 4);
    Drum(2, 0, 70.f, 0.7f, 0.12f, 0.6f, 0.25f, 16, 16, 0);
    Drum(3, 1, 70.f, 0.65f, 0.55f, 0.6f, 0.35f, 16, 4, 2);
    Vcf(3, 17, 5, 135.f, 0.f, 135.f, 0.f, 0.f, 200.f, 1.f, false);
    Bass(0.0f, 0.3f, 0.f, 2.f, 180.f, 0.2f, 40.f, 1.f, 1, 1, 16, 4, 2);
    Vcf(6, 5, 17, 64.f, 0.3f, 135.f, 0.f, 24.f, 120.f, 1.3f, false);
    fl_trk_set(6, 1, 0.55f);
    Ins(3, 0, 5, 0.35f, 0.6f, 1.f);         // the kit glued
    fl_trk_set(3, 1, 0.5f);
    Sends(1, 0.2f, 0.25f);                  // the stabs into a dotted-eighth delay
    SendFx(0.55f, 0.6f, 0.6f, 3.f, 0.4f, 0.55f, 0.5f);
    fl_master_set(1, 0.12f); fl_master_set(2, 0.5f); fl_master_set(3, 0.7f); fl_master_set(0, 1.f);   // the master compressed
}

// 118 BPM: one chord stab, mostly Cm9, short and dark, its filter opening and closing over four bars (an LFO), thrown
// into Beads' long echoes, the delay and the reverb; kick and off-beat hats, a sub bass
void DubTechno()
{
    Start(118.f, 50.f, chords::kDub);
    Osc(0, "night_drive", "poly", 0, 0, 16, 3, 3, 0.5f, 0.f);
    OscVcf(0, 17, 5, 78.f, 0.35f, 24.f, 100.f, 0.15f, 0.f, 1.2f, false);
    fl_trk_set(3, 0, 1.f); fl_trk_set(3, 1, 0.85f);
    Drum(0, 1, 33.f, 0.35f, 0.6f, 0.2f, 1.f, 16, 4, 0);
    DrumOff(1);
    Drum(2, 1, 72.f, 0.55f, 0.18f, 0.7f, 0.3f, 16, 4, 2);
    Drum(3, 0, 70.f, 0.5f, 0.4f, 0.6f, 0.12f, 16, 2, 6);
    Vcf(3, 17, 5, 125.f, 0.f, 135.f, 0.f, 0.f, 200.f, 1.f, false);
    Bass(0.f, 0.8f, 0.f, 4.f, 500.f, 0.6f, 100.f, 3.f, 0, 0, 16, 4, 0);
    Vcf(6, 17, 5, 58.f, 0.f, 135.f, 0.f, 0.f, 200.f, 1.f, false);
    Beads(0.65f, 0.55f, 0.35f, 0.7f, 0.5f, 0.55f);
    Vinyl(true, 50, 24, 10, -6.f, -6.f);
    Sends(1, 0.3f, 0.45f);                  // the chord into a long, dark delay and the reverb
    SendFx(0.75f, 0.4f, 0.6f, 3.f, 0.6f, 0.35f, 0.55f);
    // the chord's filter opening and closing over four bars (LFO 1 on its filter 2 cutoff)
    fl_lfo_set(1, 0, 0, 1007.f); fl_lfo_set(1, 0, 1, 1.f); fl_lfo_set(1, 0, 2, 9.f); fl_lfo_set(1, 0, 4, 0.2f);
}

// 64 BPM: a slow pad, one chord a bar, its cutoff drifting with Tides; the glass bells on Marbles; the mallet notes
// picked by Marbles; Beads as a big cloud. No drums.
void Ambient()
{
    Start(64.f, 50.f, chords::kAmbient);
    Osc(0, "wavetable_drift", "pad", 0, 0, 16, 1, 0, 15.f, 16.f);
    Osc(1, "wavetable_drift", "glass", 4, 1, 16, 4, 0, 3.f, 8.f);
    fl_mod_set(1, 1, 1.f); fl_mod_set(1, 0, 1.f); fl_mod_set(1, 4, 0.6f);   // Marbles: /2, clusters, deja vu
    fl_mod_set(2, 0, 0.04f); fl_mod_set(2, 5, 1.f);                         // Tides: 0.04 Hz, looping
    fl_mod_set(4, 0, 4.f); fl_mod_set(5, 0, 0.35f);                         // out 1 -> filter 2 cutoff
    Smp(1, 1, 12.f, false, 0.8f, 16, 4, 0);
    fl_trk_set(4, 2, 1.f);
    Vcf(4, 17, 5, 135.f, 0.f, 135.f, 0.f, 0.f, 200.f, 1.f, false);
    Beads(0.55f, 0.8f, 0.6f, 0.55f, 0.55f, 0.75f);
    Vinyl(false, 64, 0, 0, 0.f, 0.f);
    Sends(1, 0.4f, 0.f); Sends(5, 0.25f, 0.3f);
    SendFx(0.9f, 0.55f, 0.55f, 6.f, 0.45f, 0.5f, 0.45f);
}

// 82 BPM: the break slowed down, a dark poly on minor chords, a glass lead on the shift register, a deep bass,
// the Vinyl Sim's noise and wow
void TripHop()
{
    Start(82.f, 56.f, chords::kTripHop);
    Osc(0, "night_drive", "poly", 0, 0, 16, 2, 0, 8.f, -4.f);
    OscVcf(0, 17, 5, 84.f, 0.2f, 12.f, 92.f, 0.15f, 6.f, 1.2f, false);
    Osc(1, "wavetable_drift", "glass", 3, 0, 16, 5, 1, 2.f, -8.f);
    fl_mod_set(0, 0, 8.f); fl_mod_set(0, 1, 0.08f); fl_mod_set(0, 3, 1.f);   // shift: 8 steps, minor
    Smp(0, 0, -5.f, true, 0.45f, 16, 16, 0);
    Vcf(2, 17, 5, 100.f, 0.1f, 135.f, 0.f, 0.f, 200.f, 1.f, false);
    Bass(0.2f, 0.6f, 40.f, 3.f, 400.f, 0.5f, 120.f, 3.f, 1, 2, 16, 3, 0);
    Vcf(6, 17, 5, 62.f, 0.2f, 135.f, 0.f, 10.f, 200.f, 1.f, false);
    Vinyl(true, 80, 64, 50, -12.f, -5.f);
    Ins(2, 0, 2, 0.4f, 0.15f, 0.5f);        // the break half crushed
    Sends(1, 0.3f, 0.f); Sends(5, 0.2f, 0.3f);
    SendFx(0.6f, 0.4f, 0.6f, 4.f, 0.4f, 0.4f, 0.5f);
}

// 126 BPM: an acid line - the bass on its own steps through a resonant diode ladder with a snappy envelope: octave
// jumps, accents that open the filter (locked cutoff and envelope), slides into the next note, a step only every
// other bar and a retrig fill every fourth, and a variation (pattern B) every fourth bar - over a 909-ish kit, an
// acid stab now and then
void Acid()
{
    Start(126.f, 52.f, chords::kAcid);
    Osc(0, "acid_line", "stab", 0, 0, 16, 2, 6, 0.5f, -9.f);
    fl_trk_set(3, 0, 1.f); fl_trk_set(3, 1, 0.6f);
    Drum(0, 0, 35.f, 0.55f, 0.4f, 0.45f, 1.f, 16, 4, 0);
    Drum(1, 1, 58.f, 0.65f, 0.3f, 0.8f, 0.55f, 16, 2, 4);
    Drum(2, 0, 72.f, 0.75f, 0.1f, 0.6f, 0.25f, 16, 8, 2);
    Drum(3, 0, 72.f, 0.7f, 0.5f, 0.6f, 0.2f, 16, 2, 6);
    Vcf(3, 17, 5, 135.f, 0.f, 135.f, 0.f, 0.f, 200.f, 1.f, false);
    Bass(0.f, 0.f, 70.f, 1.f, 220.f, 0.25f, 50.f, 0.7f, 0, 0, 16, 11, 0);
    fl_trk_set(6, 2, 2.f);                  // the shift register plays it
    fl_mod_set(0, 0, 16.f); fl_mod_set(0, 1, 0.12f); fl_mod_set(0, 2, 2.f); fl_mod_set(0, 3, 0.f); fl_mod_set(0, 4, 0.f);
    Vcf(6, 6, 17, 50.f, 0.78f, 135.f, 0.f, 40.f, 170.f, 1.6f, false);
    fl_trk_set(6, 1, 0.7f);
    Vinyl(false, 64, 0, 0, 0.f, 0.f);
    Ins(6, 0, 1, 0.35f, 0.6f, 0.8f);        // the acid line driven
    Sends(6, 0.f, 0.2f); Sends(1, 0.25f, 0.f);
    SendFx(0.5f, 0.6f, 0.5f, 3.f, 0.35f, 0.6f, 0.5f);
    // the line, on track 6's steps: note (semitones over the root), accent, length (x the gate; over 1.4 it slides
    // into the next), condition (stepseq.h), retrigs
    struct S { int on, note; float vel, len; int cond, rt; };
    static const S kLine[16] = {
        {1, 0, 1.f, 0.6f, 0, 0}, {0, 0, 0, 0, 0, 0},      {1, 12, 0.6f, 0.6f, 0, 0}, {1, 0, 0.6f, 0.6f, 0, 0},
        {1, 10, 1.f, 0.6f, 0, 0}, {0, 0, 0, 0, 0, 0},     {1, 7, 0.6f, 1.6f, 0, 0},  {1, 12, 0.7f, 0.6f, 0, 0},
        {1, 0, 1.f, 0.6f, 0, 0}, {1, 3, 0.6f, 0.6f, 0, 0}, {0, 0, 0, 0, 0, 0},       {1, 15, 0.7f, 1.6f, 0, 0},
        {1, 12, 1.f, 0.6f, 0, 0}, {1, 0, 0.6f, 0.6f, 0, 0}, {1, 7, 0.6f, 0.6f, 5, 0}, {1, 10, 0.8f, 0.6f, 10, 2},
    };
    fl_seq_set(6, 0, 1.f);
    for (int i = 0; i < 16; ++i)
    {
        const S &k = kLine[i];
        fl_step_set(6, i, 0, (float)k.on); fl_step_set(6, i, 1, (float)k.note); fl_step_set(6, i, 2, k.on ? k.vel : 0.8f);
        fl_step_set(6, i, 3, k.on ? k.len : 1.f); fl_step_set(6, i, 5, (float)k.cond); fl_step_set(6, i, 6, (float)k.rt);
        if (k.on && k.vel >= 0.99f)         // an accent: the filter opens, its envelope deeper
        {
            fl_step_set(6, i, 10, 2012.f); fl_step_set(6, i, 20, 62.f);
            fl_step_set(6, i, 11, 2018.f); fl_step_set(6, i, 21, 52.f);
        }
    }
    // pattern B, the variation: the second half up a fourth, the accents harder, one more slide; chained A A A B
    fl_pat_copy(0, 1);
    fl_pat_set(1, 1.f);
    for (int i = 8; i < 16; ++i) fl_step_set(6, i, 1, fl_step_get(6, i, 1) + 5.f);
    for (int i = 0; i < 16; ++i)
        if (fl_step_get(6, i, 10) >= 0.f) { fl_step_set(6, i, 20, 70.f); fl_step_set(6, i, 21, 60.f); }
    fl_step_set(6, 9, 3, 1.6f);
    fl_step_set(6, 10, 0, 1.f); fl_step_set(6, 10, 1, 8.f); fl_step_set(6, 10, 2, 0.7f); fl_step_set(6, 10, 3, 0.6f);
    fl_pat_set(1, 0.f);
    fl_pat_set(3, 4.f);
    fl_pat_set(10, 0.f); fl_pat_set(11, 0.f); fl_pat_set(12, 0.f); fl_pat_set(13, 1.f);
    fl_pat_set(2, 1.f);
}

// 100 BPM, swung: the modal voice struck like a marimba on the lofi 9th chords, up and down, over a soft pad, a
// light kit and a round bass
void ModalScene()
{
    Start(100.f, 56.f, chords::kLofi);
    Modal(0, 0.15f, 0.f, 0.f, 0.85f, 0.35f, 0.45f, 0.32f, 0.55f, 0.45f, 0.3f, 0.55f, 16, 7, 0, 0.5f, 1, 2, 0.6f);
    Osc(0, "wavetable_drift", "pad", 0, 0, 16, 1, 0, 15.f, -2.f);
    fl_trk_set(3, 0, 1.f); fl_trk_set(3, 1, 0.75f);
    Drum(0, 0, 34.f, 0.4f, 0.5f, 0.3f, 1.f, 16, 3, 0);
    Drum(1, 1, 64.f, 0.75f, 0.25f, 0.8f, 0.45f, 16, 2, 4);
    Drum(2, 0, 70.f, 0.65f, 0.12f, 0.55f, 0.2f, 16, 6, 1);
    DrumOff(3);
    Vcf(3, 17, 5, 125.f, 0.f, 135.f, 0.f, 0.f, 200.f, 1.f, false);
    Bass(0.1f, 0.5f, 0.f, 3.f, 350.f, 0.4f, 80.f, 2.f, 1, 0, 16, 3, 0);
    Vcf(6, 17, 5, 64.f, 0.1f, 135.f, 0.f, 8.f, 160.f, 1.f, false);
    fl_trk_set(6, 1, 0.6f);
    Vinyl(true, 60, 20, 15, -8.f, -5.f);
    Sends(7, 0.3f, 0.2f); Sends(1, 0.25f, 0.f);
    SendFx(0.6f, 0.5f, 0.6f, 3.f, 0.35f, 0.5f, 0.45f);
}

struct Scene { const char *name; void (*fn)(); };
const Scene kScenes[] = {
    {"Lofi hip hop", pyoko_scene_lofi}, {"Boom bap", BoomBap}, {"Deep house", DeepHouse}, {"Dub techno", DubTechno},
    {"Ambient", Ambient}, {"Trip hop", TripHop}, {"Acid", Acid}, {"Modal", ModalScene},
};
const int kNumScenes = sizeof kScenes / sizeof kScenes[0];
}   // namespace

int pyoko_scene_count() { return kNumScenes; }
const char *pyoko_scene_name(int i) { return i >= 0 && i < kNumScenes ? kScenes[i].name : ""; }
void pyoko_scene_load(int i) { if (i >= 0 && i < kNumScenes) kScenes[i].fn(); }
