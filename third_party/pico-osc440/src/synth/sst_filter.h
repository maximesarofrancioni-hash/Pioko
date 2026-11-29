#pragma once

#include <cstddef>

namespace synth {

// One filter of the Surge Synth Team's sst-filters for a voice: any of the models in sst_filter.cpp
// (the curated list filter-lab toured), at the voice's sample rate. Builds only with OSC440_SST_FILTERS,
// with sst-filters, sst-basic-blocks and simde on the include path; the sst headers stay in the .cpp.
class SstFilter {
 public:
  static int models();
  static const char* model_name(int model);
  static int pool_used();                    // units taken so far; a filter made past pool_size() stays silent
  static int pool_size();

  SstFilter();
  void set_model(int model);                 // resets the state when it changes
  // cutoff as a MIDI note (69 = 440 Hz), resonance 0..1; ramped over the next block
  void set(float note, float resonance);
  void process_block(float* x, size_t n);    // in place
  void reset();

 private:
  int unit_ = -1;     // the sst state, in sst_filter.cpp's pool
  int model_ = -1;
};

// Four voices' filters in one sst unit, one voice per lane, the way sst-filters is built to run (SSE / NEON four
// wide): the same model on all four, each lane its own cutoff, resonance and state. A lane not processed in a block
// (an idle voice, a bypassed filter) keeps its state exactly, as a voice's own SstFilter would.
class SstQuad {
 public:
  SstQuad();
  void set_model(int model);                       // all four lanes; resets them when it changes
  void set(int lane, float note, float resonance); // that lane's coefficients, ramped over its next block
  void reset_lane(int lane);
  // n samples of up to four lanes in place; x[lane] null: that lane is not processed (its state is kept)
  void process_block(float* const x[4], size_t n);
  static int pool_used();                          // quads taken so far; one made past pool_size() stays silent
  static int pool_size();

 private:
  int unit_ = -1;     // in sst_filter.cpp's quad pool
  int model_ = -1;
};

}  // namespace synth
