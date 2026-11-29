// platform.cpp - what the browser build supplies to the engine (core/engine.h), and the scenes' exports
#include "engine.h"
#include "scenes.h"

#define API extern "C" __attribute__((used, visibility("default")))

// the samplers' RAM: 2^22 mono frames (95 s at 44.1 kHz, 16 MB, half for each sampler) in the WebAssembly memory
static float g_ram[1 << 22];

extern "C" float *pyoko_sample_ram(int *frames)
{
    *frames = 1 << 22;
    return g_ram;
}

// the scenes (core/scenes.cpp) for the page's scene buttons; the page reads the result back with the getters
API int fl_scene_count() { return pyoko_scene_count(); }
API const char *fl_scene_name(int i) { return pyoko_scene_name(i); }
API void fl_scene_load(int i) { pyoko_scene_load(i); }
API int fl_lane_preset(int lane) { return pyoko_lane_preset(lane); }
