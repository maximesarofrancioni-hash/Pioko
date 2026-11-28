// Host test of the Pi's display: runs the engine on the lofi scene, feeds src/screens.cpp as the kernel does and
// writes each screen the Pi shows as a PPM (at 4x, as on the AMOLED), plus the frames' link statistics.
//   screens OUTDIR
#include "engine.h"
#include "scenes.h"
#include "screens.h"
#include "../esp32/pyoko_link.h"
#include <cstdio>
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
    fl_init(44100.f);
    pyoko_scene_lofi();
    TUiState S = {};
    S.bPlaying = true; S.fBpm = 78.f; S.nSwing = 62; S.nTrack = 0;
    S.Track[0] = {0, 16, 3, 0, {17, 4}, {100.f, 86.f}, {0.1f, 0.12f}, false};
    S.Track[1] = {0, 16, 16, 0, {17, 4}, {135.f, 135.f}, {0.f, 0.f}, false};
    S.nPreset = pyoko_preset_find("bedroom_pop", "e-piano"); S.nProg = 1; S.nStyle = 0; S.nOctave = 0;
    S.nGate10 = 60; S.nVolume10 = 60;
    S.fSmpPitch = -3.f; S.bSmpOn = true; S.pSmpName = "demo break";
    S.bBeads = false; S.bVinyl = true; S.bVinRecon = false; S.nVinComp = 64; S.nVinNoise = 48; S.nVinWow = 40;
    S.fVinIn = -6.f; S.fVinOut = -6.f;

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
        {ScreenFilter, 0, "1-filter-osc"}, {ScreenFilter, 1, "2-filter-sampler"}, {ScreenSampler, 1, "3-sampler"},
        {ScreenFx, 0, "4-fx"}, {ScreenVinyl, 0, "5-vinyl"}};
    for (auto &s : shots)
    {
        S.nTrack = s.track;
        pyoko_ui::Show(s.screen, ms);
        pyoko_ui::Settings(S, ms);
        prevSum = changedRows; f0 = frames;
        run(ms + 2000);
        printf("%-16s %d frames in 2 s, %.1f changed rows per frame\n", s.name, frames - f0, (changedRows - prevSum) / (double)(frames - f0));
        dump(out + "/" + s.name + ".ppm");
    }
    printf("link: %ld packets (%.1f per frame), %ld bad, %ld frames where the ESP32's canvas differs\n", packets,
           packets / (double)frames, badPackets, mismatches);
    return badPackets || mismatches;
}
