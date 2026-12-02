#
# Pyoko's Pi 4 kernel (Circle, AArch64): the engine in ../core, osc440 (../third_party/pico-osc440, with
# sst-filters) and Mutable Instruments Marbles / Tides 2 / Beads / Elements (eurorack), played from kernel.cpp.
#

CIRCLEHOME ?= ../circle
LIBS_DIR   ?= ../libs
MI         ?= $(LIBS_DIR)/eurorack
O          := ../third_party/pico-osc440/src

OBJS	= main.o kernel.o $(ENGINE_OBJS)

LIBS	= $(CIRCLEHOME)/lib/sound/libsound.a \
	  $(CIRCLEHOME)/addon/fatfs/libfatfs.a \
	  $(CIRCLEHOME)/addon/SDCard/libsdcard.a \
	  $(CIRCLEHOME)/lib/usb/libusb.a \
	  $(CIRCLEHOME)/lib/input/libinput.a \
	  $(CIRCLEHOME)/lib/fs/libfs.a \
	  $(CIRCLEHOME)/lib/libcircle.a

CORE_SRC = engine.cpp scenes.cpp wave_lane.cpp mods/mods.cpp sampler.cpp fx/vinyl.cpp chords.cpp drums.cpp bass.cpp modal.cpp fx/trackfx.cpp stepseq.cpp project.cpp wavload.cpp
OSC_SRC  = synth/sst_filter.cpp dsp/buffer.cpp dsp/interpolate.cpp synth/saw_osc.cpp synth/saw_tables.cpp \
	   synth/adsr.cpp synth/wavetable_osc.cpp synth/wavetable_data.cpp synth/wavetable_plaits.cpp \
	   synth/oscillator.cpp synth/dadsr.cpp synth/mseg.cpp synth/lfo.cpp synth/triple_wave_group.cpp \
	   engine/voice_allocator.cpp engine/voice_engine.cpp
MI_SRC   = marbles/random/t_generator.cc marbles/random/x_y_generator.cc marbles/random/output_channel.cc \
	   marbles/random/lag_processor.cc marbles/random/quantizer.cc \
	   marbles/random/discrete_distribution_quantizer.cc marbles/ramp/ramp_extractor.cc marbles/resources.cc \
	   tides2/poly_slope_generator.cc tides2/resources.cc beads/dsp/processor.cc beads/dsp/delay_clock.cc \
	   beads/dsp/delay_controller.cc beads/dsp/mu_law.cc beads/dsp/trigger_generator.cc beads/resources.cc \
	   stmlib/dsp/units.cc stmlib/dsp/atan.cc stmlib/utils/random.cc plaits/resources.cc \
	   elements/dsp/exciter.cc elements/dsp/multistage_envelope.cc elements/dsp/ominous_voice.cc elements/dsp/part.cc elements/dsp/resonator.cc elements/dsp/string.cc elements/dsp/tube.cc elements/dsp/voice.cc elements/resources.cc

# the display: the page's screens (web/screen/fl_ui.c on open-mpk4's gfx.c), fed by screens.cpp, sent by the kernel
MPK4     := ../third_party/open-mpk4
UI_C     = ../web/screen/fl_ui.c $(MPK4)/gfx.c $(MPK4)/ui/ui_boot.c mini_printf.c
UI_OBJS  = build/ui/screens.o $(addprefix build/ui/,$(notdir $(UI_C:.c=.o)))

# objects under build/, mirroring their sources (eurorack has several resources.cc); defined before Rules.mk,
# whose link rule expands OBJS when it is included
ENGINE_OBJS = $(UI_OBJS) $(CORE_SRC:%.cpp=build/core/%.o) $(OSC_SRC:%.cpp=build/osc440/%.o) $(MI_SRC:%.cc=build/mi/%.o)

# kernel.cpp only sees core/engine.h and core/scenes.h, plain C / C++ declarations
EXTRAINCLUDE = -I ../core

include $(CIRCLEHOME)/Rules.mk

# The engine uses header-only parts of the C++ standard library (<cmath>, <algorithm>, <array>...), so it is built
# hosted, with the toolchain's libstdc++ headers. Nothing from libstdc++ is linked: only libm, which Circle links
# by default (STDLIB_SUPPORT=1). Own flag set: Circle's include dirs are left out (addon/linux shadows errno.h)
# and -ffreestanding / -nostdinc++ are dropped. No exceptions or RTTI. TEST: stmlib's portable code paths.
ENGINE_FLAGS = $(ARCH) $(WARNINGS) -fsigned-char -g -O3 -fno-trapping-math \
	-D__circle__=$(CIRCLEVER) -DRASPPI=$(RASPPI) -DTEST -DOSC440_SST_FILTERS -DSST_FILTER_POOL=80 -DSST_QUAD_POOL=16 -DOSC440_ENV_SILENT=1.0e-3f -DOSC440_DENSE_VOICES \
	-fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-math-errno \
	-fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
	-std=gnu++20 -I ../core -I $(O) -I $(MI) \
	-I $(LIBS_DIR)/sst-filters/include -I $(LIBS_DIR)/sst-basic-blocks/include -I $(LIBS_DIR)/simde \
	-Wno-unused-parameter -Wno-unused-variable -Wno-unused-but-set-variable -Wno-psabi \
	-Wno-deprecated-enum-float-conversion -Wno-volatile

UI_CFLAGS = $(ARCH) -fsigned-char -g $(OPTIMIZE) -std=gnu11 -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
	-fno-math-errno -w -I $(MPK4) -I $(MPK4)/ui
vpath %.c ../web/screen $(MPK4) $(MPK4)/ui .

build/ui/screens.o: screens.cpp screens.h link_tx.h ../esp32/pyoko_link.h
	@echo "  CPP   $@"
	@mkdir -p $(@D)
	@$(CPP) $(ENGINE_FLAGS) -c -o $@ $<

build/ui/%.o: %.c
	@echo "  CC    $@"
	@mkdir -p $(@D)
	@$(CC) $(UI_CFLAGS) -c -o $@ $<

build/core/%.o: ../core/%.cpp
	@echo "  CPP   $@"
	@mkdir -p $(@D)
	@$(CPP) $(ENGINE_FLAGS) -c -o $@ $<

build/osc440/%.o: $(O)/%.cpp
	@echo "  CPP   $@"
	@mkdir -p $(@D)
	@$(CPP) $(ENGINE_FLAGS) -c -o $@ $<

build/mi/%.o: $(MI)/%.cc
	@echo "  CPP   $@"
	@mkdir -p $(@D)
	@$(CPP) $(ENGINE_FLAGS) -c -o $@ $<

-include $(DEPS)
