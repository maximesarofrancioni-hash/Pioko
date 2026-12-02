// platform.cpp - what the browser build supplies to the engine (core/engine.h), and the scenes' exports
#include "engine.h"
#include "scenes.h"
#include "project.h"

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

// projects (core/project.h): the page streams them through the buffer
API uint8_t *fl_proj_buf() { return pyoko_proj_buf(); }
API int fl_proj_buf_size() { return pyoko_proj_buf_size(); }
API char *fl_proj_name(int i) { return pyoko_proj_name(i); }
API void fl_proj_save_begin() { pyoko_proj_save_begin(); }
API int fl_proj_save_next() { return pyoko_proj_save_next(); }
API void fl_proj_load_begin() { pyoko_proj_load_begin(); }
API int fl_proj_load_feed(int n) { return pyoko_proj_load_feed(n); }
API int fl_proj_load_end() { return pyoko_proj_load_end(); }
