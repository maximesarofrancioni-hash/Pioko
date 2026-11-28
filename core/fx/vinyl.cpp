#include "vinyl.h"
#include <cmath>
#include <cstring>

#include "vinyl_data.inc"
static_assert(sizeof(kVinylWords) / sizeof(kVinylWords[0]) == 286, "Vinyl program size");

static inline int32_t sat24(int32_t v) { return v > 0x7fffff ? 0x7fffff : (v < -0x800000 ? -0x800000 : v); }
static inline int32_t se24(int32_t v) { return (int32_t)((uint32_t)v << 8) >> 8; }
static inline int32_t se30(int32_t v) { return (int32_t)((uint32_t)v << 2) >> 2; }

void VinylSim::Init() {
  for (int i = 0; i < 286; i++) C_[i] = (int8_t)(kVinylWords[i] & 0xff);
  Reset();
  SetKnobs(64, 0, 0);
  SetRecon(false);
}

void VinylSim::Reset() {
  memset(ram_, 0, sizeof ram_); memset(reg_, 0, sizeof reg_); memset(rs_, 0, sizeof rs_);
  memset(eram_, 0, sizeof eram_); memset(H_, 0, sizeof H_);
  pos_ = epos_ = Aa_ = Ba_ = latch_ = wl_ = varOff_ = armed_ = lastx_ = 0; lastB_ = 1;
  eL_ = eR_ = sL_ = sR_ = GL_ = GR_ = 1.0;
}

void VinylSim::Patch8(int addr, int v) { C_[addr - 223] = (int8_t)(v & 0xff); }
void VinylSim::Patch16(int addr, int v) {
  int i = addr - 223;
  C_[i] = (int8_t)((v >> 8) & 0xff);
  C_[i + 1] = (v & 0xff) >> 1;
}

void VinylSim::SetKnobs(int comp, int noise, int wow) {
  comp &= 127; noise &= 127; wow &= 127;
  for (const auto &p : kVinylP16) Patch16(p.addr, p.table[comp]);
  for (const auto &p : kVinylP8) Patch8(p.addr, p.table[p.wow ? wow : noise]);
  for (const auto &f : kVinylFixed8) Patch8(f[0], f[1]);
  CA_ = kVinylCA[comp] / 16384.0;
}

// The browser keeps the reconstructed compressor's state across mode changes once it exists; a mode change resets the
// DSP there, and so here.
void VinylSim::SetRecon(bool recon) { recon_ = recon; }

// slots 54 / 162 load the gain register: firmware mode reads it for the meter, recon mode replaces it
int32_t VinylSim::Hook(int slot) {
  if (!recon_) {
    int32_t v = reg_[0];
    if (slot == 54) { float g = (float)(v / 8388608.0); if (g < minG_) minG_ = g; }
    return v;
  }
  double g = slot == 54 ? GL_ : GR_;
  return g >= 1 ? 0x7fffff : (int32_t)std::floor(g * 8388608 + 0.5);
}

void VinylSim::Pre(int32_t l, int32_t r) {
  const double thr = 0.0098, k = 3.5, rel = 3.05e-5, link = 0.125;
  double xl = 2.0 * l / 8388608, xr = 2.0 * r / 8388608;
  xl = xl > 1 ? 1 : xl < -1 ? -1 : xl; xr = xr > 1 ? 1 : xr < -1 ? -1 : xr;
  double ul = std::fabs(xl * eL_) - thr, ur = std::fabs(xr * eR_) - thr;
  double gl = ul > 0 ? std::fmin(1.0, k * ul * ul) : 0, gr = ur > 0 ? std::fmin(1.0, k * ur * ur) : 0;
  eL_ = std::fmin(1.0, std::fmax(0.0, eL_ * (1 - gl) + rel));
  eR_ = std::fmin(1.0, std::fmax(0.0, eR_ * (1 - gr) + rel));
  double lk = std::fmin(1.0, eL_ + eR_);
  sL_ += (lk - sL_) * link; sR_ += (lk - sR_) * link;
  GL_ = std::fmax(-1.0, std::fmin(1.0, 1 + CA_ * (sL_ - 1)));
  GR_ = std::fmax(-1.0, std::fmin(1.0, 1 + CA_ * (sR_ - 1)));
  if (GL_ < minG_) minG_ = (float)GL_;
}

void VinylSim::Process(const int32_t *inL, const int32_t *inR, int32_t *outL, int32_t *outR, int len) {
  int32_t *const ram = ram_, *const reg = reg_, *const eram = eram_;
  int8_t *const rs = rs_;
  const int32_t *const C = C_;
  int32_t pos = pos_, epos = epos_, Aa = Aa_, Ba = Ba_, latch = latch_, wl = wl_, varOff = varOff_, armed = armed_,
          lastx = lastx_, lastB = lastB_;
  int32_t A_m0 = H_[0], B_m0 = H_[1], A_m1 = H_[2], B_m1 = H_[3], A_m2 = H_[4], B_m2 = H_[5], A_m3 = H_[6],
          B_m3 = H_[7], A_q0 = H_[8], B_q0 = H_[9], A_q1 = H_[10], B_q1 = H_[11], A_q2 = H_[12], B_q2 = H_[13],
          A_q3 = H_[14], B_q3 = H_[15];
  int32_t *const H = H_;
#include "vinyl_kernel.inc"
  pos_ = pos; epos_ = epos; Aa_ = Aa; Ba_ = Ba; latch_ = latch; wl_ = wl; varOff_ = varOff; armed_ = armed;
  lastx_ = lastx; lastB_ = lastB;
}

void VinylSim::ProcessFloat(float *l, float *r, int len, double gin, double gout) {
  int32_t iL[64], iR[64], oL[64], oR[64];
  const double g = gin * 8388607, k = gout / 8388608;
  for (int o = 0; o < len; o += 64) {
    int n = len - o < 64 ? len - o : 64;
    for (int i = 0; i < n; i++) {
      double a = (double)l[o + i] * g, b = (double)r[o + i] * g;
      iL[i] = a > 8388607 ? 8388607 : a < -8388608 ? -8388608 : (int32_t)std::floor(a + 0.5);
      iR[i] = b > 8388607 ? 8388607 : b < -8388608 ? -8388608 : (int32_t)std::floor(b + 0.5);
    }
    Process(iL, iR, oL, oR, n);
    for (int i = 0; i < n; i++) { l[o + i] = (float)(oL[i] * k); r[o + i] = (float)(oR[i] * k); }
  }
}
