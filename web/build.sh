#!/bin/sh
# Browser build of filter-lab: one self-contained web/filter-lab.html with
#   - the engine (osc440's TripleWaveGroup on the wave lane, with two sst-filters models per voice) -> filterlab.wasm
#   - the open-mpk4 display (firmware gfx.c + boot, filter-lab screens in screen/fl_ui.c) -> screen.wasm
#   - a second Tides 2 slope generator that draws the TIDES screen's cycle (tides_view/) -> tides_view.wasm
#   - the SP-303 Vinyl Sim JS engine (vinyl_engine.js, vinyl_data.json)
#   - osc440's presets (../osc440bridge/presets.json, made by ../osc440bridge/dump_presets.cpp)
#   - Mutable Instruments Beads, Marbles, Tides 2, Elements (pichenettes/eurorack + stmlib, MIT) and the shift register (../core/mods/)
# LIBS_DIR: sst-filters, sst-basic-blocks, simde    MPK4: the open-mpk4 display library (default: ../third_party)
# OSC440: pico-osc440 (default: the copy in ../third_party, built with OSC440_SST_FILTERS)
# MI: pichenettes/eurorack checkout with stmlib cloned into it
set -e
L=${LIBS_DIR:-../libs}
F=${MPK4:-../third_party/open-mpk4}   # open-mpk4 firmware/src, vendored (../third_party/open-mpk4/README.md)
O=${OSC440:-../third_party/pico-osc440}/src
E=${MI:-../../eurorack}
MSRC="$E/marbles/random/t_generator.cc $E/marbles/random/x_y_generator.cc $E/marbles/random/output_channel.cc
      $E/marbles/random/lag_processor.cc $E/marbles/random/quantizer.cc $E/marbles/random/discrete_distribution_quantizer.cc
      $E/marbles/ramp/ramp_extractor.cc $E/marbles/resources.cc $E/tides2/poly_slope_generator.cc $E/tides2/resources.cc
      $E/beads/dsp/processor.cc $E/beads/dsp/delay_clock.cc $E/beads/dsp/delay_controller.cc $E/beads/dsp/mu_law.cc
      $E/beads/dsp/trigger_generator.cc $E/beads/resources.cc $E/stmlib/dsp/units.cc $E/stmlib/dsp/atan.cc $E/stmlib/utils/random.cc $E/plaits/resources.cc
      $E/elements/dsp/exciter.cc $E/elements/dsp/multistage_envelope.cc $E/elements/dsp/ominous_voice.cc $E/elements/dsp/part.cc $E/elements/dsp/resonator.cc $E/elements/dsp/string.cc $E/elements/dsp/tube.cc $E/elements/dsp/voice.cc $E/elements/resources.cc"
OSRC="$O/dsp/buffer.cpp $O/dsp/interpolate.cpp $O/synth/saw_osc.cpp $O/synth/saw_tables.cpp $O/synth/adsr.cpp
      $O/synth/wavetable_osc.cpp $O/synth/wavetable_data.cpp $O/synth/wavetable_plaits.cpp $O/synth/oscillator.cpp
      $O/synth/dadsr.cpp $O/synth/mseg.cpp $O/synth/lfo.cpp $O/synth/triple_wave_group.cpp
      $O/engine/voice_allocator.cpp $O/engine/voice_engine.cpp"
# the engine is ../core (shared with the Pi kernel); ../core before osc440: core/config/audio_config.h runs osc440 at 44.1 kHz instead of 48 kHz
emcc -std=c++20 -O3 -fno-trapping-math -msimd128 -msse4.1 -fno-exceptions -Wno-deprecated-enum-float-conversion \
  -DTEST -DOSC440_SST_FILTERS -DSST_FILTER_POOL=80 -DSST_QUAD_POOL=16 -DOSC440_ENV_SILENT=1.0e-3f -DOSC440_DENSE_VOICES -I. -I../core -I$O -I$E -I$L/sst-filters/include -I$L/sst-basic-blocks/include -I$L/simde \
  platform.cpp ../core/engine.cpp ../core/scenes.cpp ../core/wave_lane.cpp ../core/mods/mods.cpp ../core/sampler.cpp ../core/fx/vinyl.cpp ../core/chords.cpp ../core/drums.cpp ../core/bass.cpp ../core/modal.cpp ../core/fx/trackfx.cpp ../core/stepseq.cpp ../core/project.cpp ../core/wavload.cpp $O/synth/sst_filter.cpp $OSRC $MSRC -o filterlab.wasm \
  --no-entry -sSTANDALONE_WASM -sTOTAL_STACK=262144 -sINITIAL_MEMORY=50331648
# the display: 150 x 112, shown at 4x on the 600 x 450 AMOLED (600 x 448). A copy of board.h and gfx.c with that size.
mkdir -p screen/gen
sed -e 's/^#define LCD_W 160/#define LCD_W 150/' -e 's/^#define LCD_H 80/#define LCD_H 112/' $F/board.h > screen/gen/board.h
cp $F/gfx.c screen/gen/gfx.c
emcc -O2 -std=gnu11 -Iscreen/gen -I$F -I$F/ui screen/fl_ui.c screen/gen/gfx.c $F/ui/ui_boot.c -o screen.wasm \
  --no-entry -sSTANDALONE_WASM -sINITIAL_MEMORY=1048576 -sTOTAL_STACK=65536
emcc -O2 -std=c++17 -fno-exceptions -I$E tides_view/tides_cycle.cc $E/tides2/poly_slope_generator.cc $E/tides2/resources.cc \
  -o tides_view.wasm --no-entry -sSTANDALONE_WASM -sINITIAL_MEMORY=1048576 -sTOTAL_STACK=65536
python3 - <<'PY'
import base64, gzip
z = lambda f: base64.b64encode(gzip.compress(open(f, 'rb').read(), 9)).decode()
s = open('page.html').read().replace('__WASM__', z('filterlab.wasm')).replace('__SCR__', z('screen.wasm')).replace('__TDV__', z('tides_view.wasm'))
s = s.replace('__VINYL_SRC__', open('vinyl_engine.js').read()).replace('__VINYL_DATA__', open('vinyl_data.json').read())
s = s.replace('__WPRESETS__', open('../osc440bridge/presets.json').read().strip())
open('filter-lab.html', 'w').write(s)
PY
echo "wrote web/filter-lab.html"
