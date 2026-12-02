// engine.h - Pyoko's engine as a C API (core/engine.cpp). The browser build exports these from WebAssembly; the Pi 4
// kernel and the host renderer call them directly. fl_render() renders FL_BLOCK frames into fl_left() / fl_right().
#pragma once
#include <stdint.h>

#define FL_BLOCK 32

#ifdef __cplusplus
extern "C" {
#endif

// supplied by the platform: the sampler's memory (mono float frames) and its size in frames
float *pyoko_sample_ram(int *frames);

void fl_init(float sr);
void fl_render();
// the same block split for several cores: begin (sequencing), the jobs (any core, in any order, each once), end
void fl_render_begin();
int fl_render_jobs();
void fl_render_job(int j);
void fl_render_end();
// then the master (the sends' returns, the limit, the Vinyl Sim) on the block fl_render_end left, which may run on
// another core while the next block is rendered: fl_left / fl_right then hold that block
int fl_render_last();
void fl_render_master(int k);
float *fl_left();
float *fl_right();
float *fl_in_left();
float *fl_in_right();
int fl_block();
int fl_num_filters();
const char *fl_filter_name(int i);
void fl_set(int id, float v);
int fl_step();
int fl_bar();
float *fl_wbuf();
void fl_wave_preset(int count);
void fl_wave_set(int id, float v);
float fl_wave_get(int id);
void fl_wave_cfg(int k, float v);
void fl_wave_euclid(int n, int k, int r);
float *fl_wave_points(int table, float pos);
int fl_wave_chord();
int fl_wave_held();
float *fl_wave_live();
float *fl_wleft();
float *fl_wright();
void fl_mod_set(int group, int key, float v);
float *fl_mod_info();
void fl_smp_set(int key, float v);
float *fl_smp_ram();
int fl_smp_cap();
void fl_smp_loaded(int frames);
int fl_smp_len();
void fl_smp_demo();
void fl_smp_arm(int bars);
void fl_smp_trigger(int slice);
float *fl_smp_info();
uint8_t *fl_smp_overview(int cols);
void fl_vin_set(int key, float v);
float fl_vin_gain();
void fl_reset();
float fl_get(int id);
float fl_mod_get(int group, int key);
void fl_wave_sel(int i);
float fl_wave_cfg_get(int k);
float fl_smp_get(int key);
void fl_smp_sel(int i);
void fl_smp_demo_kind(int k);
void fl_smp_note(int note, float vel);
int fl_smp_zone(int note, float vel);
void fl_drum_sel(int i);
void fl_drum_set(int voice, int key, float v);
float fl_drum_get(int voice, int key);
void fl_drum_trigger(int voice);
void fl_trk_set(int t, int key, float v);
float fl_trk_get(int t, int key);
float *fl_trk_info();
int fl_num_progressions();
const char *fl_progression_name(int p);
const char *fl_chord_name(int p, int i);

void fl_slot_set(int s, int key, float v);
float fl_slot_get(int s, int key);
int fl_inst_slot(int inst);
void fl_send_set(int k, int key, float v);
float fl_send_get(int k, int key);
void fl_seq_set(int s, int key, float v);
float fl_seq_get(int s, int key);
int fl_seq_pos(int s);
void fl_seq_lane(int s);
void fl_seq_clear(int s);
void fl_step_set(int s, int i, int key, float v);
float fl_step_get(int s, int i, int key);
float fl_lock_get(int s, int code);
void fl_pat_set(int key, float v);
float fl_pat_get(int key);
void fl_pat_copy(int from, int to);
void fl_pat_clear(int p);
void fl_lfo_set(int s, int n, int key, float v);
void fl_bus_set(int b, int key, float v);
float fl_bus_get(int b, int key);
void fl_master_set(int key, float v);
float fl_master_get(int key);
float fl_lfo_get(int s, int n, int key);
void fl_pstep_set(int p, int s, int i, int key, float v);
float fl_pstep_get(int p, int s, int i, int key);
void fl_pseq_set(int p, int s, int key, float v);
float fl_pseq_get(int p, int s, int key);
void fl_midi_byte(int byte);
void fl_midi_set(int key, float v);
float fl_midi_get(int key);
void fl_perf_set(int scene, int i, int field, float v);
float fl_perf_get(int scene, int i, int field);
void fl_settle();
void fl_unsettle();
int fl_wave_params();

#ifdef __cplusplus
}
#endif
