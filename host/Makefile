# Host build of Pyoko's engine (core/), at 44.1 kHz like the Pi 4 kernel: render a WAV to check a change before
# flashing.  make -C host && ./host/render out.wav 16 lofi
# screens: the Pi's display, drawn to PPM files (./host/screens OUTDIR)
# LIBS_DIR: sst-filters, sst-basic-blocks, simde    MI: pichenettes/eurorack with stmlib cloned into it
LIBS_DIR ?= ../libs
MI ?= ../libs/eurorack
O = ../third_party/pico-osc440/src
CXXFLAGS = -std=c++20 -O3 -fno-trapping-math -fno-exceptions -DTEST -DOSC440_SST_FILTERS -DSST_FILTER_POOL=80 -DSST_QUAD_POOL=16 -DOSC440_ENV_SILENT=1.0e-3f -DOSC440_DENSE_VOICES -Wno-deprecated-enum-float-conversion \
	-I../core -I$(O) -I$(MI) -I$(LIBS_DIR)/sst-filters/include -I$(LIBS_DIR)/sst-basic-blocks/include -I$(LIBS_DIR)/simde
ifeq ($(shell uname -m),x86_64)
CXXFLAGS += -msse4.1
endif

CORE = ../core/engine.cpp ../core/scenes.cpp ../core/wave_lane.cpp ../core/mods/mods.cpp ../core/sampler.cpp ../core/fx/vinyl.cpp \
	../core/chords.cpp ../core/drums.cpp ../core/bass.cpp ../core/modal.cpp ../core/fx/trackfx.cpp ../core/stepseq.cpp ../core/project.cpp ../core/wavload.cpp
OSC = $(O)/synth/sst_filter.cpp $(O)/dsp/buffer.cpp $(O)/dsp/interpolate.cpp $(O)/synth/saw_osc.cpp \
	$(O)/synth/saw_tables.cpp $(O)/synth/adsr.cpp $(O)/synth/wavetable_osc.cpp $(O)/synth/wavetable_data.cpp \
	$(O)/synth/wavetable_plaits.cpp $(O)/synth/oscillator.cpp $(O)/synth/dadsr.cpp $(O)/synth/mseg.cpp \
	$(O)/synth/lfo.cpp $(O)/synth/triple_wave_group.cpp $(O)/engine/voice_allocator.cpp $(O)/engine/voice_engine.cpp
MIS = $(MI)/marbles/random/t_generator.cc $(MI)/marbles/random/x_y_generator.cc $(MI)/marbles/random/output_channel.cc \
	$(MI)/marbles/random/lag_processor.cc $(MI)/marbles/random/quantizer.cc \
	$(MI)/marbles/random/discrete_distribution_quantizer.cc $(MI)/marbles/ramp/ramp_extractor.cc \
	$(MI)/marbles/resources.cc $(MI)/tides2/poly_slope_generator.cc $(MI)/tides2/resources.cc \
	$(MI)/beads/dsp/processor.cc $(MI)/beads/dsp/delay_clock.cc $(MI)/beads/dsp/delay_controller.cc \
	$(MI)/beads/dsp/mu_law.cc $(MI)/beads/dsp/trigger_generator.cc $(MI)/beads/resources.cc \
	$(MI)/stmlib/dsp/units.cc $(MI)/stmlib/dsp/atan.cc $(MI)/stmlib/utils/random.cc $(MI)/plaits/resources.cc \
	$(MI)/elements/dsp/exciter.cc $(MI)/elements/dsp/multistage_envelope.cc $(MI)/elements/dsp/ominous_voice.cc $(MI)/elements/dsp/part.cc $(MI)/elements/dsp/resonator.cc $(MI)/elements/dsp/string.cc $(MI)/elements/dsp/tube.cc $(MI)/elements/dsp/voice.cc $(MI)/elements/resources.cc

MPK4 = ../third_party/open-mpk4
SCREEN = ../web/screen/fl_ui.c $(MPK4)/gfx.c $(MPK4)/ui/ui_boot.c

all: render screens

render: Makefile render.cpp $(CORE) $(OSC) $(MIS) $(wildcard ../core/*.h ../core/*/*.h $(O)/*/*.h)
	$(CXX) $(CXXFLAGS) render.cpp $(CORE) $(OSC) $(MIS) -o $@ -pthread

# the Pi's display (src/screens.cpp + the page's screens), drawn to PPMs:  ./host/screens OUTDIR
screen-objs/%.o: %.c
	@mkdir -p $(@D)
	$(CC) -std=gnu11 -O2 -w -I$(MPK4) -I$(MPK4)/ui -c $< -o $@
SCREEN_OBJS = $(patsubst %.c,screen-objs/%.o,$(notdir $(SCREEN)))
vpath %.c ../web/screen $(MPK4) $(MPK4)/ui

screens: Makefile screens.cpp ../src/screens.cpp ../src/screens.h $(SCREEN_OBJS) $(CORE) $(OSC) $(MIS) $(wildcard ../core/*.h ../core/*/*.h $(O)/*/*.h)
	$(CXX) $(CXXFLAGS) -I../src screens.cpp ../src/screens.cpp $(SCREEN_OBJS) $(CORE) $(OSC) $(MIS) -o $@

clean:
	rm -rf render screens screen-objs
