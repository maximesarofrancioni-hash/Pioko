// The only translation unit of osc440 that includes sst-filters.
#include "synth/sst_filter.h"

#include <cmath>
#include <cstring>

#include "config/audio_config.h"
#include "sst/filters.h"

namespace synth {
namespace {

namespace sf = sst::filters;

struct Model {
  sf::FilterType type;
  int sub;
  const char* name;
  float gain;   // makeup gain, so the models play at roughly equal loudness
};

// filter-lab's tour: one or two characteristic variants of each model, with its makeup gains
const Model kModels[] = {
    {sf::fut_lp12, sf::st_Standard, "LP 12 dB (Vember SVF)", 0.98f},
    {sf::fut_lp24, sf::st_Driven, "LP 24 dB driven", 1.02f},
    {sf::fut_lpmoog, sf::st_lpmoog_24dB, "Legacy Ladder 24 dB", 0.84f},
    {sf::fut_vintageladder, sf::st_vintage_type1, "Vintage Ladder - Runge-Kutta", 2.71f},
    {sf::fut_vintageladder, sf::st_vintage_type2_compensated, "Vintage Ladder - Huovilainen (bass comp)", 0.68f},
    {sf::fut_vintageladder, sf::st_vintage_type3, "Vintage Ladder - Huovilainen 2010", 3.02f},
    {sf::fut_diode, sf::st_diode_24dB, "Diode Ladder 24 dB (TB-303-ish)", 1.07f},
    {sf::fut_diode, sf::st_diode_12dB, "Diode Ladder 12 dB", 0.95f},
    {sf::fut_k35_lp, sf::st_k35_moderate, "K35 LP (MS-20) moderate", 0.48f},
    {sf::fut_k35_lp, sf::st_k35_extreme, "K35 LP (MS-20) extreme", 0.39f},
    {sf::fut_k35_hp, sf::st_k35_heavy, "K35 HP (MS-20) heavy", 0.49f},
    {sf::fut_obxd_2pole_lp, sf::st_obxd2pole_pushed, "OB-Xd 12 dB LP pushed (SEM-ish)", 0.71f},
    {sf::fut_obxd_2pole_bp, sf::st_obxd2pole_standard, "OB-Xd 12 dB BP", 2.46f},
    {sf::fut_obxd_4pole, sf::st_obxd4pole_24dB, "OB-Xd 24 dB LP", 1.27f},
    {sf::fut_obxd_xpander, sf::st_obxdxpander_lp4, "OB-Xd Xpander LP4", 1.28f},
    {sf::fut_obxd_xpander, sf::st_obxdxpander_hp2lp1, "OB-Xd Xpander HP2+LP1", 1.49f},
    {sf::fut_obxd_xpander, sf::st_obxdxpander_ph3, "OB-Xd Xpander phaser 3", 0.63f},
    {sf::fut_cytomic_svf, sf::st_cytomic_lp, "Cytomic SVF LP", 0.55f},
    {sf::fut_cytomic_svf, sf::st_cytomic_bp, "Cytomic SVF BP", 0.95f},
    {sf::fut_cytomic_cascade_lp, sf::st_cascade_driven_compensated, "Cascade SVF LP driven", 0.36f},
    {sf::fut_tripole, sf::st_tripole_LLL3, "Tri-pole LLL (out 3)", 2.69f},
    {sf::fut_tripole, sf::st_tripole_LHL2, "Tri-pole LHL (out 2)", 2.35f},
    {sf::fut_cutoffwarp_lp, sf::st_cutoffwarp_ojd3, "Cutoff Warp LP - OJD x3", 0.63f},
    {sf::fut_resonancewarp_lp, sf::st_resonancewarp_tanh4, "Resonance Warp LP - tanh x4", 1.95f},
    {sf::fut_bp24, sf::st_Driven, "BP 24 dB driven", 0.73f},
    {sf::fut_notch12, sf::st_Notch, "Notch 12 dB", 0.61f},
    {sf::fut_comb_pos, sf::st_comb_pos_100, "Comb + 100%", 0.55f},
};
constexpr int kNumModels = sizeof(kModels) / sizeof(kModels[0]);
constexpr int kDelayLen = sf::utilities::MAX_FB_COMB + sf::utilities::SincTable::FIRipol_N;

// One sst unit per filter. sst runs four lanes at once; a voice's filter uses lane 0.
struct Unit {
  sf::QuadFilterUnitState qfu;
  float delay[kDelayLen];
  sf::FilterCoefficientMaker<> coef;
  sf::FilterUnitQFPtr fn = nullptr;
};
#ifndef SST_FILTER_POOL
#define SST_FILTER_POOL 64   // 2 filters x 8 voices x 2 groups (Pyoko, with two osc440s and four VCF tracks: 80)
#endif
constexpr int kPool = SST_FILTER_POOL;
alignas(16) Unit g_pool[kPool];
int g_used = 0;

void clear(Unit& u) {
  std::memset(&u.qfu, 0, sizeof(u.qfu));
  std::memset(u.delay, 0, sizeof(u.delay));
  u.qfu.DB[0] = u.delay;
  u.qfu.active[0] = static_cast<int>(0xffffffff);
  u.coef.Reset();
  u.coef.setSampleRateAndBlockSize(static_cast<float>(audio::kSampleRate), audio::kBlockSize);
}

}  // namespace

int SstFilter::models() { return kNumModels; }
const char* SstFilter::model_name(int model) { return model >= 0 && model < kNumModels ? kModels[model].name : ""; }

int SstFilter::pool_used() { return g_used; }
int SstFilter::pool_size() { return kPool; }

SstFilter::SstFilter() {
  if (g_used < kPool) {
    unit_ = g_used++;
    clear(g_pool[unit_]);
  }
}

void SstFilter::set_model(int model) {
  if (model < 0) model = 0;
  if (model >= kNumModels) model = kNumModels - 1;
  if (model == model_ || unit_ < 0) return;
  model_ = model;
  Unit& u = g_pool[unit_];
  clear(u);
  u.fn = sf::GetQFPtrFilterUnit(kModels[model].type, static_cast<sf::FilterSubType>(kModels[model].sub));
}

void SstFilter::set(float note, float resonance) {
  if (unit_ < 0 || model_ < 0) return;
  Unit& u = g_pool[unit_];
  float cut = note - 69.0f;   // sst: semitones from A440
  cut = cut < -60.0f ? -60.0f : (cut > 66.0f ? 66.0f : cut);
  resonance = resonance < 0.0f ? 0.0f : (resonance > 0.99f ? 0.99f : resonance);
  u.coef.MakeCoeffs(cut, resonance, kModels[model_].type, static_cast<sf::FilterSubType>(kModels[model_].sub),
                    nullptr, false);
  u.coef.updateState(u.qfu, 0);
}

void SstFilter::process_block(float* x, size_t n) {
  if (unit_ < 0 || model_ < 0) return;
  Unit& u = g_pool[unit_];
  if (!u.fn) return;
  const float gain = kModels[model_].gain;
  alignas(16) float in[4] = {0.0f, 0.0f, 0.0f, 0.0f}, out[4];
  for (size_t i = 0; i < n; ++i) {
    in[0] = x[i];
    SIMD_MM(store_ps)(out, u.fn(&u.qfu, SIMD_MM(load_ps)(in)));
    x[i] = out[0] * gain;
  }
  // a filter that blew up (NaN, runaway) starts again rather than silencing the voice
  if (!(std::fabs(x[n - 1]) < 1e4f)) {
    clear(u);
    for (size_t i = 0; i < n; ++i) x[i] = 0.0f;
  }
}

void SstFilter::reset() {
  if (unit_ < 0) return;
  Unit& u = g_pool[unit_];
  sf::FilterUnitQFPtr fn = u.fn;
  clear(u);
  u.fn = fn;
}

// ---- four lanes
namespace {
struct QuadUnit {
  sf::QuadFilterUnitState qfu;
  float delay[4][kDelayLen];
  sf::FilterCoefficientMaker<> coef[4];
  sf::FilterUnitQFPtr fn = nullptr;
};
#ifndef SST_QUAD_POOL
#define SST_QUAD_POOL 8    // 2 filters x 2 groups x 2 quads: one osc440 (Pyoko, with two: 16)
#endif
constexpr int kQuadPool = SST_QUAD_POOL;
QuadUnit g_quads[kQuadPool];
int g_quads_used = 0;

inline float lane_of(const SIMD_M128& v, int lane) { alignas(16) float a[4]; SIMD_MM(store_ps)(a, v); return a[lane]; }
inline void set_lane(SIMD_M128& v, int lane, float x) { alignas(16) float a[4]; SIMD_MM(store_ps)(a, v); a[lane] = x; v = SIMD_MM(load_ps)(a); }

void clear_lane(QuadUnit& u, int lane) {
  for (auto& r : u.qfu.R) set_lane(r, lane, 0.0f);
  for (auto& c : u.qfu.C) set_lane(c, lane, 0.0f);
  for (auto& c : u.qfu.dC) set_lane(c, lane, 0.0f);
  std::memset(u.delay[lane], 0, sizeof(u.delay[lane]));
  u.qfu.DB[lane] = u.delay[lane];
  u.qfu.WP[lane] = 0;
  u.qfu.active[lane] = static_cast<int>(0xffffffff);
  u.coef[lane].Reset();
  u.coef[lane].setSampleRateAndBlockSize(static_cast<float>(audio::kSampleRate), audio::kBlockSize);
}
void clear_quad(QuadUnit& u) {
  std::memset(&u.qfu, 0, sizeof(u.qfu));   // (as SstFilter's units: sst's own sampleRate fields stay 0)
  for (int l = 0; l < 4; ++l) clear_lane(u, l);
}

// a lane's state, saved while the lane sits out a block
struct LaneState {
  float C[sf::n_cm_coeffs], dC[sf::n_cm_coeffs], R[sf::n_filter_registers];
};
void save_lane(const QuadUnit& u, int lane, LaneState& s) {
  for (int k = 0; k < sf::n_cm_coeffs; ++k) { s.C[k] = lane_of(u.qfu.C[k], lane); s.dC[k] = lane_of(u.qfu.dC[k], lane); }
  for (int k = 0; k < sf::n_filter_registers; ++k) s.R[k] = lane_of(u.qfu.R[k], lane);
}
void restore_lane(QuadUnit& u, int lane, const LaneState& s) {
  for (int k = 0; k < sf::n_cm_coeffs; ++k) { set_lane(u.qfu.C[k], lane, s.C[k]); set_lane(u.qfu.dC[k], lane, s.dC[k]); }
  for (int k = 0; k < sf::n_filter_registers; ++k) set_lane(u.qfu.R[k], lane, s.R[k]);
}
}  // namespace

int SstQuad::pool_used() { return g_quads_used; }
int SstQuad::pool_size() { return kQuadPool; }

SstQuad::SstQuad() {
  if (g_quads_used < kQuadPool) {
    unit_ = g_quads_used++;
    clear_quad(g_quads[unit_]);
  }
}

void SstQuad::set_model(int model) {
  if (model < 0) model = 0;
  if (model >= kNumModels) model = kNumModels - 1;
  if (model == model_ || unit_ < 0) return;
  model_ = model;
  QuadUnit& u = g_quads[unit_];
  clear_quad(u);
  u.fn = sf::GetQFPtrFilterUnit(kModels[model].type, static_cast<sf::FilterSubType>(kModels[model].sub));
}

void SstQuad::set(int lane, float note, float resonance) {
  if (unit_ < 0 || model_ < 0) return;
  QuadUnit& u = g_quads[unit_];
  float cut = note - 69.0f;   // sst: semitones from A440
  cut = cut < -60.0f ? -60.0f : (cut > 66.0f ? 66.0f : cut);
  resonance = resonance < 0.0f ? 0.0f : (resonance > 0.99f ? 0.99f : resonance);
  u.coef[lane].MakeCoeffs(cut, resonance, kModels[model_].type, static_cast<sf::FilterSubType>(kModels[model_].sub),
                          nullptr, false);
  u.coef[lane].updateState(u.qfu, lane);
}

void SstQuad::reset_lane(int lane) {
  if (unit_ < 0) return;
  clear_lane(g_quads[unit_], lane);
}

void SstQuad::process_block(float* const x[4], size_t n) {
  if (unit_ < 0 || model_ < 0) return;
  QuadUnit& u = g_quads[unit_];
  if (!u.fn) return;
  bool any = false;
  LaneState saved[4];
  for (int l = 0; l < 4; ++l) {
    if (x[l]) { any = true; continue; }
    save_lane(u, l, saved[l]);           // sits out: its state comes back untouched
    u.qfu.active[l] = 0;                 // (the comb's delay line and the OB-Xd's damping honour this)
  }
  if (any) {
    const float gain = kModels[model_].gain;
    alignas(16) float in[4], out[4];
    for (size_t i = 0; i < n; ++i) {
      for (int l = 0; l < 4; ++l) in[l] = x[l] ? x[l][i] : 0.0f;
      SIMD_MM(store_ps)(out, u.fn(&u.qfu, SIMD_MM(load_ps)(in)));
      for (int l = 0; l < 4; ++l)
        if (x[l]) x[l][i] = out[l] * gain;
    }
  }
  for (int l = 0; l < 4; ++l) {
    if (!x[l]) {
      restore_lane(u, l, saved[l]);
      u.qfu.active[l] = static_cast<int>(0xffffffff);
    } else if (!(std::fabs(x[l][n - 1]) < 1e4f)) {   // a lane that blew up starts again, as SstFilter's
      clear_lane(u, l);
      for (size_t i = 0; i < n; ++i) x[l][i] = 0.0f;
    }
  }
}

}  // namespace synth
