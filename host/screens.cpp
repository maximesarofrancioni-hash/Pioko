// Host test of the Pi's display: runs the engine on the lofi scene, feeds src/screens.cpp as the kernel does and
// writes each screen the Pi shows as a PPM (at 4x, as on the AMOLED), plus the frames' link statistics.
//   screens OUTDIR
#include "engine.h"
#include "scenes.h"
#include "screens.h"
#include "../esp32/pyoko_link.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static std::vector<float> g_ram(1 << 22);
extern "C" float *pyoko_sample_ram(int *frames) { *frames = (int)g_ram.size(); return g_ram.data(); }

static void dump(const std::string &path)
{
    const int W = pyoko_ui::Width(), H = pyoko_ui::Height(), K = 4;
    const uint8_t *fb = (const uint8_t *)pyoko_ui::Framebuffer();
    FILE *f = fopen(path.c_str(), "wb");
    fprintf(f, "P6\n%d %d\n255\n", W * K, H * K);
    for (int y = 0; y < H * K; y++)
        for (int x = 0; x < W * K; x++)
        {
            int i = (y / K) * W + x / K;
            unsigned c = fb[i * 2] << 8 | fb[i * 2 + 1];   // big-endian RGB565, as the panel takes it
            unsigned r = c >> 11 & 31, g = c >> 5 & 63, b = c & 31;
            unsigned char px[3] = {(unsigned char)(r << 3 | r >> 2), (unsigned char)(g << 2 | g >> 4), (unsigned char)(b << 3 | b >> 2)};
            fwrite(px, 1, 3, f);
        }
    fclose(f);
}

int main(int argc, char **argv)
{
    std::string out = argc > 1 ? argv[1] : ".";
    const int scene = argc > 2 ? atoi(argv[2]) : 2;
    fl_init(44100.f);
    pyoko_scene_load(scene);
    TUiState S = {};
    S.bPlaying = true; S.nTrack = 0; S.nSlot = 1; S.nFxFocus = 0; S.nStep = 2; S.nFxTarget = 0; S.nDrumVoice = 0; S.pScene = pyoko_scene_name(scene);
    S.pSmpName[0] = "demo break"; S.pSmpName[1] = "mallets";
    printf("scene %s\n", S.pScene);

    // the ESP32's side of the link (esp32/main/main.c): checks each packet, copies its rows into its canvas
    static uint8_t esp[PYOKO_LINK_H][PYOKO_LINK_W * 2];
    long packets = 0, badPackets = 0, mismatches = 0;
    auto sendFrame = [&]() {
        pyoko_ui::LinkFrame();
        uint8_t p[PYOKO_LINK_PACKET];
        bool end = !pyoko_ui::LinkBusy();
        while (pyoko_ui::LinkBusy())
        {
            pyoko_ui::LinkNext(p);
            packets++;
            int y = p[2], n = p[3];
            unsigned sum = 0;
            for (int i = 0; i < n * PYOKO_LINK_W * 2; i++) sum += p[PYOKO_LINK_HEADER + i];
            bool ok = p[0] == 'P' && p[1] == 'Y' && n >= 1 && n <= PYOKO_LINK_ROWS && y + n <= PYOKO_LINK_H &&
                      (uint16_t)sum == (uint16_t)(p[6] | p[7] << 8);
            if (!ok) { badPackets++; continue; }
            memcpy(esp[y], p + PYOKO_LINK_HEADER, (size_t)n * PYOKO_LINK_W * 2);
            end = p[4] & PYOKO_LINK_END;
        }
        if (end && memcmp(esp, pyoko_ui::Framebuffer(), sizeof esp)) mismatches++;
    };
    unsigned ms = 0;
    double audio = 0;
    int frames = 0, changedRows = 0, prevSum = 0;
    std::vector<uint16_t> last(pyoko_ui::Width() * pyoko_ui::Height());
    pyoko_ui::Init(ms);
    pyoko_ui::Settings(S, ms);
    auto run = [&](unsigned until) {
        for (; ms < until; ms += 33)
        {
            for (; audio < ms * 44.1; audio += FL_BLOCK) fl_render();
            pyoko_ui::Live(S, ms);
            if (pyoko_ui::Frame(ms))
            {
                frames++;
                sendFrame();
                const uint16_t *fb = pyoko_ui::Framebuffer();
                const int W = pyoko_ui::Width();
                for (int y = 0; y < pyoko_ui::Height(); y++)
                    if (memcmp(&last[y * W], fb + y * W, W * 2)) { changedRows++; memcpy(&last[y * W], fb + y * W, W * 2); }
            }
        }
    };
    run(6000);
    dump(out + "/0-seq.ppm");
    prevSum = changedRows;
    int f0 = frames;
    run(9000);
    printf("SEQ playing: %d frames in 3 s, %.1f changed rows per frame\n", frames - f0, (changedRows - prevSum) / (double)(frames - f0));
    const struct { int screen, track; const char *name; } shots[] = {
        {ScreenTrack, 1, "1-t2-sampler"}, {ScreenTrack, 2, "2-t3-drums"}, {ScreenTrack, 3, "3-t4-sampler2"},
        {ScreenTrack, 4, "4-t5-osc2"}, {ScreenTrack, 5, "5-t6-bass"}, {ScreenFilter, 5, "6-filter-bass"},
        {ScreenFx, 0, "7-fx"}, {ScreenVinyl, 0, "8-vinyl"}, {ScreenTrack, 6, "9-t7-modal"}, {ScreenFilter, 6, "10-filter-modal"}, {ScreenTrack, 7, "11-t8-beads"}, {ScreenTFx, 0, "12-track1-fx"}, {ScreenTrack, 8, "13-t7-drums2"}, {ScreenSteps, 5, "14-t6-steps"}, {ScreenLfo, 0, "15-t1-lfo"},
        {ScreenPerf, 0, "16-perform"}, {ScreenPerf, 0, "17-msg-project"}, {ScreenPerf, 0, "18-msg-sample"}};
    // track 1's FX: a drive and a filter, sends; track 7 becomes the second drum machine
    fl_slot_set(1, 10, 1.f); fl_slot_set(1, 20, 3.f); fl_slot_set(1, 4, 0.3f); fl_slot_set(1, 5, 0.5f); fl_slot_set(1, 3, -0.4f);
    bool swapped = false;
    for (auto &s : shots)
    {
        if (s.screen == ScreenLfo) { S.nSlot = 1; fl_lfo_set(1, 0, 0, 1002); fl_lfo_set(1, 0, 1, 1); fl_lfo_set(1, 0, 4, 0.3f); fl_lfo_set(1, 0, 2, 5);
                                     fl_lfo_set(1, 1, 0, 4); fl_lfo_set(1, 1, 3, 0); fl_lfo_set(1, 1, 2, 2.f); fl_lfo_set(1, 1, 4, 0.5f); }
        if (s.screen == ScreenPerf) { fl_slot_set(3, 8, 1.f); fl_slot_set(6, 8, 1.f); fl_perf_set(-1, 0, 0, 0.6f); fl_seq_set(0, 9, 1.f); }
        if (s.screen == ScreenSteps) { fl_seq_set(6, 0, 1); fl_step_set(6, 2, 10, 2012); fl_step_set(6, 2, 5, 5); fl_step_set(6, 2, 6, 2); }
        if (s.track == 8 && !swapped) { fl_slot_set(7, 0, 3.f); fl_trk_set(9, 0, 1.f); fl_drum_sel(1); swapped = true; }
        S.nTrack = s.track; S.nSlot = fl_inst_slot(s.track + 1) ? fl_inst_slot(s.track + 1) : 1;
        pyoko_ui::Settings(S, ms);
        pyoko_ui::Show(s.screen, ms);
        pyoko_ui::Settings(S, ms);
        const bool msg = s.name[3] == 'm' && s.name[4] == 's';
        if (msg && s.name[7] == 'p') pyoko_ui::Message("Project 3", "Saved", "412 KB on the card", 2, 8, ms);
        if (msg && s.name[7] == 's') pyoko_ui::Message("Sample 40 / 120", "amen_break_170bpm", "& loads it", 39, 120, ms);
        prevSum = changedRows; f0 = frames;
        run(ms + (msg ? 700 : 2000));
        printf("%-16s %d frames in 2 s, %.1f changed rows per frame\n", s.name, frames - f0, (changedRows - prevSum) / (double)(frames - f0));
        dump(out + "/" + s.name + ".ppm");
    }
    printf("link: %ld packets (%.1f per frame), %ld bad, %ld frames where the ESP32's canvas differs\n", packets,
           packets / (double)frames, badPackets, mismatches);
    return badPackets || mismatches;
}
