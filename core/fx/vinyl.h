#pragma once
// The SP-303 Vinyl Sim: its effects DSP program (Roland MR2, decoded from the firmware) run sample by sample at
// 44.1 kHz on 24-bit integers. C++ port of web/vinyl_engine.js (VinylMR2), bit-exact with it; the kernel is
// generated from the browser's by gen_vinyl.py.
#include <cstdint>

class VinylSim {
public:
  void Init();       // knobs 64 / 0 / 0, firmware compressor
  void Reset();      // clears the DSP state (the browser does this on a compressor mode change)
  void SetKnobs(int comp, int noise, int wow);   // 0..127 each
  void SetRecon(bool recon);                     // false: the firmware's compressor, true: the reconstructed one
  bool recon() const { return recon_; }
  void Process(const int32_t *inL, const int32_t *inR, int32_t *outL, int32_t *outR, int len);
  // floats in and out, with input / output gains (linear): the browser worklet's conversion
  void ProcessFloat(float *l, float *r, int len, double gin, double gout);
  float TakeMinGain() { float g = minG_; minG_ = 1.f; return g; }   // gain reduction meter

private:
  int32_t Hook(int slot);
  void Pre(int32_t l, int32_t r);
  void Patch8(int addr, int v);
  void Patch16(int addr, int v);

  int32_t C_[286];
  int32_t ram_[128], reg_[8], H_[16];
  int8_t rs_[8];
  int32_t eram_[1 << 18];
  int32_t pos_, epos_, Aa_, Ba_, latch_, wl_, varOff_, armed_, lastx_, lastB_;
  bool recon_ = false;
  double CA_ = 0;
  // reconstructed compressor
  double eL_, eR_, sL_, sR_, GL_, GR_;
  float minG_ = 1.f;
};
