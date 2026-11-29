// Host benchmark of every sst-filters model (docs/filter-costs.md): one voice per unit (SstFilter), four (SstQuad).
// every sst model: ns per voice-sample, one voice per unit (SstFilter) and four per unit (SstQuad)
#include "synth/sst_filter.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <algorithm>
using namespace synth;
int main()
{
    const int B = 16, blocks = 20000;     // 320k samples per voice
    float buf[4][B];
    unsigned r = 1;
    auto noise = [&] { r = r * 1664525u + 1013904223u; return (float)(int)(r >> 8) / 8388608.f - 1.f; };
    struct Row { int m; double mono, quad; };
    Row rows[27];
    static SstFilter mono;    // one unit, reused
    static SstQuad quad;
    for (int m = 0; m < SstFilter::models(); m++)
    {
        double best[2] = {1e9, 1e9};
        for (int rep = 0; rep < 3; rep++)
        {
            mono.set_model((m + 1) % 27); mono.set_model(m);
            auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < blocks; b++)
            {
                mono.set(60.f + 24.f * std::sin(b * 0.01f), 0.4f);
                for (int i = 0; i < B; i++) buf[0][i] = noise() * 0.5f;
                mono.process_block(buf[0], B);
            }
            double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (blocks * B);
            best[0] = std::min(best[0], ns);
            quad.set_model((m + 1) % 27); quad.set_model(m);
            float *x[4] = {buf[0], buf[1], buf[2], buf[3]};
            t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < blocks; b++)
            {
                for (int l = 0; l < 4; l++) quad.set(l, 60.f + 24.f * std::sin(b * 0.01f + l), 0.4f);
                for (int l = 0; l < 4; l++) for (int i = 0; i < B; i++) buf[l][i] = noise() * 0.5f;
                quad.process_block(x, B);
            }
            ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (blocks * B * 4);
            best[1] = std::min(best[1], ns);
        }
        rows[m] = {m, best[0], best[1]};
    }
    std::sort(rows, rows + 27, [](const Row &a, const Row &b) { return a.mono > b.mono; });
    double cheap = rows[26].mono;
    printf("%-44s %8s %8s %8s\n", "model (by cost, one voice per unit)", "ns/smp", "x cheap", "quad ns");
    for (auto &w : rows) printf("%2d %-41s %8.1f %8.1f %8.1f\n", w.m + 1, SstFilter::model_name(w.m), w.mono, w.mono / cheap, w.quad);
}
