/* Pyoko (ぴょこ) screens, for a 600 x 450 AMOLED: drawn on a 150 x 112 RGB565 canvas, shown at 4x = 600 x 448
 * (each canvas pixel a 4x4 block - the chunky dot-matrix look of the original 160 x 80 screen; 1 row spare top and bottom).
 * Built on the firmware's own gfx.c (primitives, 3x5 dot-matrix font, themes); the splash is a terminal boot log,
 * following its layout rules: status strip y 0..7, hero zone y 8..92, footer y 93..111: line 1 = the front panel encoders, line 2 = the 4 encoders under the screen with the four knob columns,
 * popups that take over the hero zone (enter 140 ms, hold 800 ms, exit 110 ms), afterglow on phosphor themes.
 *
 * Screens: FILTER (the voice's two sst-filters models: routing, names, combined response), VINYL (the SP-303
 *          Vinyl Sim on the master bus: platter, gain reduction), and one per page of the instrument. */
#include <string.h>
#include <stdio.h>
/* the firmware's board.h says 160 x 80; build.sh makes a copy with 150 x 112 (screen/gen) that gfx.c builds with too */
#include "ui_int.h"

/* layout */
#define FOOT_Y (H - 19)              /* footer rule: two parameter lines under it */
#define GT 37                        /* graph zone top */
#define GB (FOOT_Y - 5)              /* graph zone bottom (floor) */
#define GH (GB - GT)                 /* graph height */
#define NCOL ((W - 8) / 4 + 1)       /* LED columns on the 4 px pitch: 36 */
#define XR (W - 3)                   /* right edge for right-aligned text */

#define API __attribute__((used, visibility("default")))

const theme_t *T = &EMBER;          /* the theme of the frame being drawn (ui_boot.c reads it) */
uint32_t ui_chord_flash;

enum { SCR_FL_HOME, SCR_FL_FILTER, SCR_FL_EUCLID, SCR_FL_VINYL, SCR_FL_WAVE, SCR_FL_ENV, SCR_FL_LFO, SCR_FL_WFLT, SCR_FL_PLAY, SCR_FL_SHIFT, SCR_FL_MARBLES, SCR_FL_BEADS, SCR_FL_MATRIX, SCR_FL_SAMPLER, SCR_FL_FX, SCR_FL_SAMP_AMP, SCR_FL_DRUMS, SCR_FL_BASS, SCR_FL_MODAL, SCR_FL_TFX, SCR_FL_STEPS, SCR_FL_TLFO, SCR_FL_PERF, SCR_FL_N };
enum { POP_OFF, POP_FL_KNOB, POP_FL_MODEL, POP_FL_MSG };
enum { ENTER_MS = 140, HOLD_MS = 800, EXIT_MS = 110, BINS = 64 };

static uint16_t fb[W * H];
static uint8_t glow[W * H / 4];
static char sbuf[96];                /* string in-box from JS */

static struct {
    int screen, theme, playing, bpm;
    int filter, nfilt, step, bar, bars_per, sweep;
    int res, cut, env, drv;          /* res x100, cut st, env %, drive dB x10 */
    int fc;                          /* current base cutoff, Hz */
    int sel;                         /* lane being edited */
    uint8_t spec[BINS];              /* 0..42 px (no longer drawn) */
    uint8_t resp[2][64];             /* filter responses (0 filter lab, 1 osc440), one point per LED column, 0..GH px */
    char fam[40], var[40];           /* model name, split: family / variant */
    int v_on, v_mode, v_comp, v_noise, v_wow, v_in, v_gr;   /* vinyl: knobs 0..127, in dB x10, gain reduction dB x10 (<= 0) */
    uint32_t v_peak_t; int v_peak;   /* gain-reduction peak hold */
    /* wave (osc440): the selected oscillator's wave, 128 points -64..63 */
    int8_t w_pts[128];
    int w_osc, w_pos, w_lvl, w_cut, w_res, w_chord, w_held, w_wt;   /* pos x10, lvl %, cut note, res % */
    char w_name[24], w_mode[24], w_info[24];
    /* PLAY: the wave lane - preset group, play mode, octave, volume dB x10, chord 0..3, its Euclid pattern */
    char p_group[24]; int p_mode, p_oct, p_vol, p_steps, p_hits, p_rot, p_on;
    /* shared by SHIFT / MARBLES / TIDES / BEADS: title, subtitle and footer text set from the page */
    char m_title[20], m_sub[44], m_fl[4][6], m_fv[4][8];
    char f_l[8][6], f_v[8][8];        /* the two parameter lines, from the page: 0-3 front panel, 4-7 screen encoders */
    uint8_t s_ov[W];                 /* SAMPLER: peak per column over the whole sample, 0..255 */
    int s_len, s_start, s_end, s_slices, s_mode, s_last, s_rec, s_prog, s_pos[4];   /* region / positions 0..1000 */
    int s_steps, s_hits, s_rot, s_on;
    int s_nb; int16_t s_b[17];       /* slice edges 0..1000 */
    uint16_t sh_bits; int sh_len; int8_t sh_hist[16];
    uint8_t mb_t[32], mb_x1[32], mb_x3[32]; int mb_n;          /* per 16th: t1|t3<<1, X in 0..255 */
    int8_t td[4][128]; int td_n;                                /* Tides outputs, -64..63 */
    int b_time, b_size, b_dens, b_pitch, b_freeze, b_in, b_out; /* Beads, 0..100 */
    int fx_bon;                      /* FX: Beads on (the Vinyl Sim's is v_on) */
    int trk;                         /* the track the screen shows, 1..6 (0: none), in the status strip */
    /* DRUMS: per voice (kick, snare, closed hat, open hat) its pattern, on, model; the last trigger's time */
    int dr_n[4], dr_k[4], dr_r[4], dr_on[4], dr_model[4], dr_sel; uint32_t dr_t[4];
    /* BASS: the note played on each of the last 16 steps (-1 none), its lane, the note sounding */
    int8_t bs_note[16]; int bs_n, bs_k, bs_r, bs_on, bs_cur;
    /* MODAL (track 7, Elements): model, exciter bow / blow / strike, resonator geometry / brightness / damping /
     * position / space (0..100), its lane, the note sounding (-1 none), the exciter and resonator meters (0..100) */
    int el_model, el_exc[3], el_res[5], el_n, el_k, el_r, el_on, el_note, el_mexc, el_mres;
    uint32_t el_hit; int el_was, el_hnote;        /* the screen's last hit (its animations run from it) */
    /* TRACK FX: the slot's two inserts (type, three controls 0..100), its level (0..150), pan (-100..100), sends */
    int tf_type[2], tf_p[2][3], tf_lvl, tf_pan, tf_snd[2];
    /* STEPS: the 16 steps of the page shown: flags (bit 0 a trig, 1 a lock, 2 a condition, 3 retrigs, 4 past the
     * length), velocity 0..100; the selected step and the one playing on this page (-1 none) */
    uint8_t st_f[16], st_v[16]; int st_sel, st_pos;
    /* LFO: the track's two LFOs' outputs, the last 128 frames (-100..100), whether each is on */
    int8_t lf_h[2][128]; int lf_n, lf_on[2];
    int sa_atk, sa_dec, sa_lvl, sa_fenv, sa_fdec;   /* the sampler track's AMP: attack, decay ms (0 hold), level %, filter env st, its decay ms */
    char mx_txt[10][16]; int mx_amt[10], mx_n, mx_focus;         /* MATRIX: up to 10 rows, amount -1000..1000 */
    /* ENV: per envelope attack/decay/release ms, sustain %, live level 0..1000 */
    int e_a[3], e_d[3], e_s[3], e_r[3], e_lv[3], e_amt_lad, e_amt_svf, e_gate10, e_ppg[3];
    char e_sub[40];
    char chords[32];                 /* PLAY: the progression's 4 chord names, 'AM|F|C|G' */                  /* ENV subtitle: where env 3 goes */
    int e_focus;                     /* 0 env 1 (filters), 1 env 2 (amp), 2 env 3 */
    /* LFO 1: one cycle of its shape (-64..63), phase 0..1000 (-1: no voice), rate x100, delay ms */
    int8_t l_pts[128]; int l_ph, l_rate, l_dly; char l_shape[12];
    /* W FILTER: response in dB, 128 points 20 Hz..20 kHz (0 = -48 dB .. 60 = +12 dB), cutoff x positions */
    uint8_t w_spec[BINS]; int f_svf_hz, f_lad_hz, f_res, f_drv10, f_par, f_svf_note, f_lad_note;   /* WT FLT: wave-lane spectrum, cutoffs in Hz (svf 0: out of the path) */
    /* popup */
    int pop, pop_t0, pop_last, pop_touch, pop_seen, kpos;
    char kname[16], kval[16], kunit[8];
    char msg[40], msg2[40]; int msg_idx, msg_cnt;      /* the message popup: kname its title, then these */
    int pf_mutes, pf_fill, pf_fader, pf_kinds; uint32_t pf_t[8];   /* PERFORM */
    /* frame pacing */
    int theme_drawn, drawn_any;
    uint32_t drawn, boot_t0;
    int boot_on;
} M;

/* ---------------------------------------------------------------- chrome */
static void status(uint32_t now)
{
    static const char *const NAMES[SCR_FL_N] = { "", "", "", "VINYL", "WAVE", "ENV", "TIDES", "FILTER", "SEQ", "SHIFT", "MARBLES", "BEADS", "MATRIX", "SAMPLER", "FX", "AMP", "DRUMS", "BASS", "MODAL", "TRACK FX", "STEPS", "LFO", "PERFORM" };
    char b[16];
    gfx_rect(0, 0, W, 7, T->bg);
    snprintf(b, sizeof b, "%02d", M.screen + 1); gfx_text(b, 2, 1, T->dim, 1);
    int ex = gfx_text(NAMES[M.screen], 12, 1, T->ink, 1);
    if (M.trk > 0) { snprintf(b, sizeof b, "T%d", M.trk); gfx_text(b, ex + 4, 1, T->accent, 1); }
    int x = W - 2 - gfx_text_w("BPM", 1);
    gfx_text("BPM", x, 1, T->dim, 1);
    snprintf(b, sizeof b, "%d", M.bpm); x -= 2 + gfx_text_w(b, 1); gfx_text(b, x, 1, T->ink, 1);
    int beat = (M.step >> 2) & 3;
    bool early = (M.step & 3) == 0;
    x -= 18;
    for (int i = 0; i < 4; i++)
        gfx_rect(x + i * 4, 2, 3, 3, i == beat && M.playing && early ? (i == 0 ? T->accent : T->ink) : T->line);
    gfx_rect(0, UI_STATUS_H - 1, W, 1, T->line);
}

/* the footer: two lines of four columns. Line 1 is what the four front panel encoders turn, line 2 what the
 * four encoders under the screen turn; the page sets both (scr_foot). Each column a dim label, the value in that
 * column's colour. The screens still pass their old single line, which is ignored. */
void ui_footer(const char *l0, const char *v0, const char *l1, const char *v1,
               const char *l2, const char *v2, const char *l3, const char *v3)
{
    (void)l0; (void)v0; (void)l1; (void)v1; (void)l2; (void)v2; (void)l3; (void)v3;
    gfx_rect(0, FOOT_Y, W, 1, T->line);
    for (int r = 0; r < 2; r++)
        for (int i = 0; i < 4; i++) {
            const char *l = M.f_l[r * 4 + i], *v = M.f_v[r * 4 + i];
            if (!l[0]) continue;
            int x = i * (W / 4) + 2, y = FOOT_Y + 3 + r * 8;
            gfx_text(l, x, y, T->dim, 1);
            gfx_text(v, x + gfx_text_w(l, 1) + 2, y, tk(i), 1);
        }
    gfx_rect(W / 4 - 1, FOOT_Y + 2, 1, 15, T->line);    /* faint column rules */
    gfx_rect(W / 2 - 1, FOOT_Y + 2, 1, 15, T->line);
    gfx_rect(3 * W / 4 - 1, FOOT_Y + 2, 1, 15, T->line);
}

/* ---------------------------------------------------------------- filter graphs */
static int fx_of(int hz)            /* 30 Hz .. 16 kHz, log, onto x 2..W-3 */
{
    if (hz < 30) hz = 30;
    float r = __builtin_logf((float)hz / 30.f) / __builtin_logf(16000.f / 30.f);
    int x = 2 + (int)(r * (float)(W - 5));
    return x < 2 ? 2 : x > W - 3 ? W - 3 : x;
}

/* Filter response as an LED matrix: 39 columns on a 4 px pitch (30 Hz .. 16 kHz), rows every 4 px.
 * The curve is a round LED (3x3 without corners) at its exact height; the matrix below it is lit dim
 * (the infill), the LEDs above are faint. The column at the cutoff is lit in the marker colour. */
static void led_round(int x, int y, uint16_t c) { gfx_rect(x - 1, y, 3, 1, c); gfx_rect(x, y - 1, 1, 3, c); }
static int led_col(int x) { int i = (x - 4 + 2) / 4; return i < 0 ? 0 : (i > NCOL - 1 ? NCOL - 1 : i); }
static void resp_graph(const uint8_t *r, int mark1, uint16_t c1, int mark2, uint16_t c2)
{
    const int top = GT, bot = GB;
    for (int i = 0; i < NCOL; i++) {
        int x = 4 + i * 4, h = r[i] > GH ? GH : r[i], cy = bot - h;
        uint16_t mc = i == mark1 ? c1 : (i == mark2 ? c2 : 0);
        for (int y = bot; y >= top; y -= 4) {
            if (y > cy + 2) gfx_rect(x - 1, y - 1, 2, 2, mc ? mc : T->dim);
            else if (y < cy - 2) gfx_px(x, y, T->line);
        }
        led_round(x, cy, mc ? mc : T->ink);
    }
}

/* every screen's head: the title as big as fits (3x, 2x or 1x), the subtitle under it; returns its y */
static int mod_head_text(const char *title, const char *sub)
{
    int sc = 4 + gfx_text_w(title, 2) <= W - 4 ? 2 : 1;
    gfx_text(title, 4, 11, T->ink, sc);
    int y = 11 + 5 * sc + 4;
    gfx_text(sub, 4, y, T->dim, 1);
    return y;
}

static void scr_vinyl(uint32_t now)
{
    char b[24];
    /* platter: 24 dots turning at 33 1/3 rpm, the label dot in the accent; wow wobbles its speed */
    int32_t wob = M.v_wow * (int32_t)gfx_sin(now * 65536u / 1700u) / 32768;      /* +-127 */
    uint32_t ph = (uint32_t)((uint64_t)now * 65536u * 5u / 9000u) + (uint32_t)(wob * 40);   /* 33.3 rpm = 0.555 rev/s */
    const int px = 32, py = 52;                                 /* the platter's centre */
    for (int r = 0; r < 4; r++) {
        int rad = 28 - r * 7, n = 26 - r * 5;
        for (int k = 0; k < n; k++) {
            int x, y; gfx_ring_pt(px, py, rad, n, (int32_t)ph, 65536, k, &x, &y);
            bool mark = r == 0 && k == 0;
            gfx_rect(x - 1, y - 1, 2, 2, !M.playing ? T->line : mark ? T->accent : r == 0 ? T->ink : T->dim);
        }
    }
    gfx_rect(px - 1, py - 1, 3, 3, M.v_on ? T->accent : T->line);  /* spindle */
    if (M.v_noise && M.playing && M.v_on) {                      /* crackle: a few hashed dots on the record */
        uint32_t h = now / 45 * 2654435761u;
        int c = 1 + M.v_noise / 32;
        for (int i = 0; i < c; i++) {
            h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
            int x, y; gfx_ring_pt(px, py, 6 + (int)(h % 22), 48, 0, 65536, (int)(h >> 8) % 48, &x, &y);
            gfx_px(x, y, T->ink);
        }
    }
    /* right: name, model, state */
    const int rx = 68;
    gfx_text("VINYL SIM", rx, 11, T->ink, 2);
    gfx_text(M.v_mode ? "RECONSTRUCTED" : "FIRMWARE", rx, 25, T->dim, 1);
    if (!M.v_on) { gfx_text("BYPASS", rx, 44, T->warn, 2); }
    else {
        int gr = M.v_gr < -240 ? -240 : M.v_gr;                   /* down to -24 dB */
        if (gr < M.v_peak || (int32_t)(now - M.v_peak_t) > 900) { M.v_peak = gr; M.v_peak_t = now; }
        snprintf(b, sizeof b, "%d.%d", -gr / 10, -gr % 10);
        int e = gfx_text(b, rx, 36, T->ink, 3);
        gfx_text("GR", e + 3, 40, T->dim, 1);
        gfx_text("DB", e + 3, 46, T->dim, 1);
        /* meter: 20 cells over 24 dB, filled from the left as the gain drops */
        for (int i = 0; i < 20; i++) {
            int lo = i * 12, hi = (i + 1) * 12;
            bool on = lo < -gr, pk = M.v_peak < 0 && lo <= -M.v_peak && hi > -M.v_peak;
            gfx_rect(rx + i * 4, 62, 3, 12, on ? (i < 5 ? T->ink : T->accent) : pk ? T->dim : T->line);
        }
        gfx_text("0", rx, 77, T->dim, 1); gfx_text("12", rx + 37, 77, T->dim, 1); gfx_text("24", rx + 79 - gfx_text_w("24", 1), 77, T->dim, 1);
    }
    char c[6], n[6], w[6], in[8];
    snprintf(c, sizeof c, "%d", M.v_comp); snprintf(n, sizeof n, "%d", M.v_noise); snprintf(w, sizeof w, "%d", M.v_wow);
    snprintf(in, sizeof in, "%+d", M.v_in / 10);
    ui_footer("CMP", c, "NOI", n, "WOW", w, "IN", in);
}

/* ---------------------------------------------------------------- WAVE: osc440, the selected oscillator's wave */
static void scr_wave(uint32_t now)
{
    char b[24];
    /* the wave: 96 x 40 box, dotted centre line, 128 points squeezed to 96 columns */
    const int x0 = 3, y0 = 12, bw = 82, bh = 52, cy = y0 + bh / 2;
    gfx_frame(x0 - 1, y0 - 1, bw + 2, bh + 2, T->line);
    gfx_line(x0, cy, x0 + bw - 1, cy, T->line, true);
    int py = -1;
    for (int x = 0; x < bw; x++) {
        int v = M.w_pts[x * 128 / bw];   /* 128 points over the box */
        int y = cy - v * (bh / 2 - 1) / 64;
        if (py >= 0) gfx_line(x0 + x - 1, py, x0 + x, y, T->ink, false); else gfx_px(x0 + x, y, T->ink);
        py = y;
    }
    /* table position: 64 waves as ticks, the current one in the accent */
    if (M.w_wt) {
        for (int i = 0; i < 64; i++) {
            int x = x0 + i * 5 / 4;
            bool cur = i == M.w_pos / 10;
            gfx_rect(x, 67, 1, cur ? 6 : (i % 8 ? 2 : 4), cur ? T->accent : T->dim);
        }
        snprintf(b, sizeof b, "%d.%d", M.w_pos / 10, M.w_pos % 10);
        gfx_text(b, x0 + bw - gfx_text_w(b, 2), 76, T->accent, 2);
        gfx_text("POS", x0, 79, T->dim, 1);
    } else gfx_text(M.w_mode, x0, 70, T->dim, 2);
    /* right column: preset, oscillator, what plays */
    int rx = 90;
    int sc = rx + gfx_text_w(M.w_name, 2) <= W - 2 ? 2 : 1;
    gfx_text(M.w_name, rx, 11, T->ink, sc);
    int y = sc == 2 ? 26 : 20;
    for (int i = 0; i < 3; i++) {
        bool act = i == M.w_osc;
        snprintf(b, sizeof b, "%d", i + 1);
        if (act) { gfx_rect(rx + i * 9, y, 8, 7, tk(1)); gfx_text(b, rx + i * 9 + 2, y + 1, T->bg, 1); }
        else { gfx_frame(rx + i * 9, y, 8, 7, T->line); gfx_text(b, rx + i * 9 + 2, y + 1, T->dim, 1); }
    }
    gfx_text("OSC", rx + 29, y + 1, T->dim, 1);
    gfx_text(M.w_wt ? M.w_mode : "VA", rx, y + 11, T->ink, 1);
    gfx_text(M.w_info, rx, y + 20, T->dim, 1);
    /* voices held */
    gfx_text("VOICES", rx, y + 33, T->dim, 1);
    for (int i = 0; i < 16; i++) gfx_rect(rx + (i % 8) * 7, y + 41 + (i / 8) * 7, 5, 5, i < M.w_held ? (M.playing ? T->accent : T->ink) : T->line);
    char p[8], l[8], c[8], r[8];
    snprintf(p, sizeof p, "%d", M.w_pos / 10); snprintf(l, sizeof l, "%d", M.w_lvl);
    snprintf(c, sizeof c, "%d", M.w_cut); snprintf(r, sizeof r, "%d", M.w_res);
    ui_footer("POS", p, "LVL", l, "CUT", c, "RES", r);
}

/* ---------------------------------------------------------------- ENV: env 1 (filters) and env 2 (amp) */
static int tw(int ms) { /* time -> width, log-ish: 1 ms ~ 1 px, 10 s ~ 15 px */
    int w = 1; while (ms > 1 && w < 16) { ms = ms * 10 / 18; w++; } return w;
}
static void ms_text(char *b, int n, int ms)
{
    if (ms < 1000) snprintf(b, n, "%d", ms); else snprintf(b, n, "%d.%dS", ms / 1000, ms / 100 % 10);
}
/* osc440's Dadsr shapes: exponential mode attacks toward 1.3 (1.466 time constants, reaching 1 at the end),
 * decays and releases fall over 4.6 time constants; PPG mode is linear. One point per pixel. */
static int env_level(int i, int seg, float t, int sy, int top, int bot)
{
    float s = M.e_s[i] / 100.f, v;
    bool ex = !M.e_ppg[i];
    switch (seg) {
    case 0: v = ex ? 1.3f * (1.f - __builtin_expf(-1.466f * t)) : t; break;
    case 1: v = ex ? s + (1.f - s) * __builtin_expf(-4.6f * t) : 1.f - (1.f - s) * t; break;
    case 2: v = s; break;
    default: v = ex ? s * __builtin_expf(-4.6f * t) : s * (1.f - t); break;
    }
    if (v > 1.f) v = 1.f;
    if (v < 0.f) v = 0.f;
    (void)sy;
    return bot - (int)(v * (float)(bot - top) + 0.5f);
}
/* ENV in the FILTER screen's style: the same LED matrix, one envelope at a time (the one selected for editing).
 * Its curve is the round LEDs in its own colour over the dim infill; while a note sounds, the infill lights in
 * the accent up to its live level. The last three columns are a meter: each envelope's live level in its colour. */
#define ENV_COLS (NCOL - 4)              /* curve columns; one gap column, then the three meter columns */
static void env_columns(int i, float k, uint8_t *out)
{
    int len[4], w = ENV_COLS * 4;
    len[0] = (int)(tw(M.e_a[i]) * k); len[1] = (int)(tw(M.e_d[i]) * k); len[3] = (int)(tw(M.e_r[i]) * k);
    len[2] = w - len[0] - len[1] - len[3];
    for (int c = 0; c < ENV_COLS; c++) {
        int x = c * 4 + 2, seg = 0;
        while (seg < 3 && x >= len[seg]) { x -= len[seg]; seg++; }
        int n = len[seg] < 1 ? 1 : len[seg];
        float t = (float)x / (float)n; if (t > 1.f) t = 1.f;
        out[c] = (uint8_t)(GB - env_level(i, seg, t, 0, GT, GB));
    }
}
/* n distinct colours: each takes its own footer hue if no earlier one has it, else the first free of
 * ink, warn, accent, dim, line (single-hue themes; the accent last of the hues, as ENV lights its fill in it) */
static void distinct_colours(uint16_t *out, const int *hue, int n)
{
    for (int i = 0; i < n; i++) {
        const uint16_t cand[6] = { hue[i] < 0 ? T->ink : tk(hue[i]), T->ink, T->warn, T->accent, T->dim, T->line };
        out[i] = cand[5];
        for (int j = 0; j < 6; j++) {
            bool used = false;
            for (int u = 0; u < i; u++) if (out[u] == cand[j]) used = true;
            if (!used) { out[i] = cand[j]; break; }
        }
    }
}
/* AMP (env 2) in the ink like the filter lab's curve, FLT (env 1) in the second footer hue like the
 * wavetable filters', E3 in the third */
static void env_colours(uint16_t col[3])
{
    const int hue[3] = { -1, 1, 2 };     /* AMP, FLT, E3 */
    uint16_t c[3];
    distinct_colours(c, hue, 3);
    col[1] = c[0]; col[0] = c[1]; col[2] = c[2];
}
static void scr_env(void)
{
    static const char *const NAME[3] = { "1 FILTERS", "2 AMP", "3 MOD" };
    static const char *const SHORT[3] = { "FLT", "AMP", "E3" };
    const int f = M.e_focus % 3;
    uint16_t col[3];
    env_colours(col);
    /* subtitle: the one selected (and where env 3 goes when it is) */
    char b[48];
    snprintf(b, sizeof b, "%s  %s", NAME[f], f == 2 ? M.e_sub + (M.e_sub[0] == 'E' && M.e_sub[1] == '3' ? 3 : 0) : (M.e_ppg[f] ? "LINEAR" : "EXP"));
    int ly = mod_head_text("ENVELOPES", b);
    /* the three as tabs beside the title (else on the subtitle line): the selected one in its colour and
     * underlined, the others dim; each keeps its coloured LED, the key to the meter */
    int lw = 0;
    for (int e = 0; e < 3; e++) lw += 10 + gfx_text_w(SHORT[e], 1);
    int lx = XR + 1, lyy = 4 + gfx_text_w("ENVELOPES", 2) + 4 <= XR + 1 - lw ? 14 : ly;
    for (int e = 2; e >= 0; e--) {
        int tw_ = gfx_text_w(SHORT[e], 1);
        lx -= tw_;
        gfx_text(SHORT[e], lx, lyy, e == f ? col[e] : T->dim, 1);
        if (e == f) gfx_rect(lx, lyy + 6, tw_ - 1, 1, col[e]);
        lx -= 5; led_round(lx + 1, lyy + 2, col[e]); lx -= 5;
    }
    int n = tw(M.e_a[f]) + tw(M.e_d[f]) + tw(M.e_r[f]);
    float k = (float)(ENV_COLS * 4 - ENV_COLS * 4 / 5) / (float)(n ? n : 1);
    uint8_t cv[NCOL];
    env_columns(f, k, cv);
    const int top = GT, bot = GB;
    int live = M.playing && M.e_lv[f] > 0 ? (bot - top) * M.e_lv[f] / 1000 : -1;
    for (int c = 0; c < ENV_COLS; c++) {
        int x = 4 + c * 4, cy = bot - (cv[c] > GH ? GH : cv[c]);
        for (int y = bot; y >= top; y -= 4) {
            if (y > cy + 2) gfx_rect(x - 1, y - 1, 2, 2, bot - y <= live ? T->accent : T->dim);
            else if (y < cy - 2) gfx_px(x, y, T->line);
        }
        led_round(x, cy, col[f]);
    }
    /* the meter: FLT AMP E3, each a faint column with its live level */
    for (int e = 0; e < 3; e++) {
        int x = 4 + (NCOL - 3 + e) * 4;
        for (int y = bot; y >= top; y -= 4) gfx_px(x, y, T->line);
        if (M.playing && M.e_lv[e] > 0) led_round(x, bot - (bot - top) * M.e_lv[e] / 1000, col[e]);
    }
    char a[8], d[8], s[8], r[8];
    ms_text(a, sizeof a, M.e_a[f]); ms_text(d, sizeof d, M.e_d[f]); snprintf(s, sizeof s, "%d", M.e_s[f]); ms_text(r, sizeof r, M.e_r[f]);
    ui_footer("ATK", a, "DEC", d, "SUS", s, "REL", r);
}

/* ---------------------------------------------------------------- LFO 1: one cycle, live phase */
static void scr_lfo(void)
{
    const int x0 = 2, y0 = 10, bw = 112, bh = 44, cy = y0 + bh / 2;
    gfx_frame(x0 - 1, y0 - 1, bw + 2, bh + 2, T->line);
    gfx_line(x0, cy, x0 + bw - 1, cy, T->line, true);
    int py = -1;
    for (int x = 0; x < bw; x++) {
        int y = cy - M.l_pts[x * 128 / bw] * (bh / 2 - 2) / 64;
        if (py >= 0) gfx_line(x0 + x - 1, py, x0 + x, y, T->ink, false); else gfx_px(x0 + x, y, T->ink);
        py = y;
    }
    if (M.l_ph >= 0 && M.playing) {
        int x = x0 + M.l_ph * (bw - 1) / 1000, y = cy - M.l_pts[M.l_ph * 127 / 1000] * (bh / 2 - 2) / 64;
        gfx_line(x, y0, x, y0 + bh - 1, T->accent, true);
        gfx_rect(x - 1, y - 1, 3, 3, T->accent);
    }
    char b[16];
    gfx_text(M.l_shape, 118, 10, T->ink, 2);
    snprintf(b, sizeof b, "%d.%02dHZ", M.l_rate / 100, M.l_rate % 100); gfx_text(b, 118, 24, T->ink, 1);
    if (M.l_dly) { snprintf(b, sizeof b, "DLY %d", M.l_dly); gfx_text(b, 118, 32, T->dim, 1); }
    gfx_text(M.w_name, 118, 46, T->dim, 1);
    char r[10], d[8];
    snprintf(r, sizeof r, "%d.%02d", M.l_rate / 100, M.l_rate % 100); snprintf(d, sizeof d, "%d", M.l_dly);
    ui_footer("RATE", r, "SHP", M.l_shape, "DLY", d, "PH", M.l_ph >= 0 && M.playing ? "RUN" : "-");
}

/* ---------------------------------------------------------------- FILTER: the voice's two sst-filters models (osc440 filter 1 and 2): the routing as the title, each model's name
 * in its colour (dim while fully open, when the track leaves it out), the combined response as on the
 * other filter graphs, each cutoff's column lit in its filter's colour and numbered at the top */
static void mod_foot(void);
static void scr_wflt(void)
{
    const int hue[2] = { 1, 2 };
    uint16_t col[2];
    distinct_colours(col, hue, 2);
    gfx_text(M.f_par ? "PARALLEL" : "SERIES", 4, 10, T->ink, 2);
    static const char *const TRK[10] = { "OSC", "SAMPLER", "DRUMS", "SAMPLER 2", "OSC 2", "BASS", "MODAL", "BEADS", "DRUMS 2", "BASS 2" };
    const char *trk = TRK[(unsigned)M.sel % 10];          /* the machine shown */
    gfx_text(trk, XR + 1 - gfx_text_w(trk, 1), 13, T->dim, 1);
    const bool open1 = M.f_svf_hz <= 0, open2 = M.f_lad_hz <= 0;   /* fully open: left out */
    char b[40];
    snprintf(b, sizeof b, "1 %s", M.fam); gfx_text(b, 4, 22, open1 ? T->dim : col[0], 1);
    snprintf(b, sizeof b, "2 %s", M.var); gfx_text(b, 4, 29, open2 ? T->dim : col[1], 1);
    int c2 = open2 ? -1 : led_col(fx_of(M.f_lad_hz)), c1 = open1 ? -1 : led_col(fx_of(M.f_svf_hz));
    resp_graph(M.resp[1], c2, col[1], c1, col[0]);
    for (int f = 0; f < 2; f++) {
        int c = f ? c2 : c1;
        if (c < 0) continue;
        int x = 4 + c * 4;
        gfx_rect(x - 2, GT - 1, 5, 7, T->bg);
        gfx_text(f ? "2" : "1", x - 1, GT, col[f], 1);
    }
    mod_foot();
}

/* ---------------------------------------------------------------- FX: the effects chain on the mix of both tracks:
 * Beads, then the Vinyl Sim, each a block lit while on (dim and OFF when bypassed) with three of its values */
static void fx_block(int x, int y, int w, int h, int n, const char *name, bool on, const char *const lab[3], const int val[3])
{
    if (on) { gfx_rect(x, y, w, h, T->surf); gfx_frame(x, y, w, h, T->accent); } else gfx_frame(x, y, w, h, T->line);
    char b[16];
    snprintf(b, sizeof b, "%d %s", n, name);
    gfx_text(b, x + 3, y + 3, on ? T->ink : T->dim, 1);
    const char *st = on ? "ON" : "OFF";
    gfx_text(st, x + w - 2 - gfx_text_w(st, 1), y + 3, on ? T->accent : T->dim, 1);
    for (int i = 0; i < 3; i++) {
        snprintf(b, sizeof b, "%d", val[i]);
        gfx_text(lab[i], x + 3, y + 13 + i * 8, T->dim, 1);
        gfx_text(b, x + w - 3 - gfx_text_w(b, 1), y + 13 + i * 8, on ? tk(i) : T->line, 1);
    }
}
static void scr_fx(void)
{
    mod_head_text("FX", "BEADS > VINYL SIM");
    static const char *const BL[3] = { "TIME", "SIZE", "DENS" }, *const VL[3] = { "COMP", "NOISE", "WOW" };
    const int bv[3] = { M.b_time, M.b_size, M.b_dens }, vv[3] = { M.v_comp, M.v_noise, M.v_wow };
    const int y = 40, w = 66, h = 40;
    fx_block(3, y, w, h, 1, "BEADS", M.fx_bon, BL, bv);
    gfx_text(">", W / 2 - 1, y + h / 2 - 2, T->dim, 1);
    fx_block(W - 3 - w, y, w, h, 2, "VINYL", M.v_on, VL, vv);
    mod_foot();
}

/* ---------------------------------------------------------------- AMP (sampler track): its attack / decay on the
 * FILTER screen's LED matrix (the infill dim, the curve round LEDs in the ink), the filter envelope over it in the
 * second colour when it has an amount; one linear time axis for both */
static void scr_samp_amp(void)
{
    char b[48];
    snprintf(b, sizeof b, "%s  LVL %d%%  FENV %+d", M.trk == 3 ? "DRUMS" : M.trk == 4 ? "SAMPLER 2" : M.trk == 6 ? "BASS" : "SAMPLER",
             M.sa_lvl, M.sa_fenv);
    mod_head_text("AMP", b);
    float atk = M.sa_atk < 1 ? 1.f : (float)M.sa_atk, dec = (float)M.sa_dec, fdec = M.sa_fdec < 1 ? 1.f : (float)M.sa_fdec;
    float T_ = atk + (dec > 0.f ? dec : 400.f);
    if (M.sa_fenv && 3.f * fdec > T_) T_ = 3.f * fdec;
    if (T_ > 10000.f) T_ = 10000.f;
    uint8_t amp[NCOL];
    int fy[NCOL];
    for (int c = 0; c < NCOL; c++) {
        float t = (float)c / (float)(NCOL - 1) * T_;
        float a = t < atk ? t / atk : (dec > 0.f ? __builtin_expf(-6.9f * (t - atk) / dec) : 1.f);
        amp[c] = (uint8_t)(a * (float)GH + 0.5f);
        fy[c] = GB - (int)(__builtin_expf(-t / fdec) * (float)GH + 0.5f);
    }
    resp_graph(amp, -1, 0, -1, 0);
    if (M.sa_fenv) {
        const int hue[2] = { 1, 2 };
        uint16_t col[2];
        distinct_colours(col, hue, 2);
        for (int c = 0; c < NCOL; c++) led_round(4 + c * 4, fy[c], col[0]);
    }
    mod_foot();
}

/* ---------------------------------------------------------------- DRUMS: four voices, each its Euclidean row; the
 * name lights on a hit, the voice the keys edit framed */
static int mod_head(void);
static bool euclid_hit(int s, int n, int k, int r)
{
    if (n <= 0 || k <= 0) return false;
    int i = ((s + r) % n + n) % n;
    return (i * k) % n < k;
}
static void scr_drums(uint32_t now)
{
    static const char *const NAME[4] = { "KICK", "SNARE", "HAT", "OPEN" };
    mod_head();
    for (int v = 0; v < 4; v++) {
        int y = 34 + v * 12;
        bool flash = M.dr_on[v] && (int32_t)(now - M.dr_t[v]) < 110;
        if (v == M.dr_sel) gfx_frame(0, y - 1, 30, 11, T->dim);
        gfx_text(NAME[v], 3, y + 2, !M.dr_on[v] ? T->line : flash ? T->accent : T->ink, 1);
        for (int s = 0; s < 16; s++) {
            int x = 32 + s * 6;
            bool h = euclid_hit(s, M.dr_n[v], M.dr_k[v], M.dr_r[v]), here = M.playing && s == M.step;
            if (h) gfx_rect(x, y, 5, 9, here ? T->accent : M.dr_on[v] ? tk(v) : T->line);
            else if (here) gfx_frame(x, y, 5, 9, T->accent);
            else gfx_rect(x + 2, y + 4, 1, 1, T->line);
        }
    }
    mod_foot();
}

/* BASS: the notes of the last 16 steps as a roll (higher up), the sounding note big, its lane */
static void scr_bass(void)
{
    static const char *const NN[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    mod_head();
    int lo = 127, hi = 0;
    for (int i = 0; i < 16; i++) if (M.bs_note[i] >= 0) { if (M.bs_note[i] < lo) lo = M.bs_note[i]; if (M.bs_note[i] > hi) hi = M.bs_note[i]; }
    if (hi < lo) { lo = 36; hi = 48; }
    if (hi - lo < 12) { int c = (hi + lo) / 2; lo = c - 6; hi = c + 6; }
    const int top = GT, bot = GB - 14;
    for (int i = 0; i < 16; i++) {
        int x = 3 + i * 6, n = M.bs_note[i];
        if (n < 0) { gfx_rect(x + 2, bot, 1, 1, T->line); continue; }
        int y = bot - (n - lo) * (bot - top - 3) / (hi - lo);
        gfx_rect(x, y, 5, 3, i == ((M.step + 15) & 15) ? T->accent : T->ink);
    }
    if (M.bs_cur >= 0) {
        char b[8];
        snprintf(b, sizeof b, "%s%d", NN[M.bs_cur % 12], M.bs_cur / 12 - 1);
        gfx_text(b, XR - gfx_text_w(b, 3), top + 4, T->accent, 3);
    }
    int ly = GB - 9;
    gfx_text("BS", 2, ly + 2, M.bs_on ? T->dim : T->line, 1);
    if (!M.bs_on) gfx_text("M", 12, ly + 2, T->warn, 1);
    for (int s = 0; s < 16; s++) {
        int x = 18 + s * 6;
        bool h = euclid_hit(s, M.bs_n, M.bs_k, M.bs_r), here = M.playing && s == M.step;
        if (h) gfx_rect(x, ly, 5, 9, here ? T->accent : M.bs_on ? T->ink : T->line);
        else if (here) gfx_frame(x, ly, 5, 9, T->accent);
        else gfx_rect(x + 2, ly + 4, 1, 1, T->line);
    }
    mod_foot();
}

/* MODAL: Elements as an instrument. The modal resonator draws its partials: spread by GEOMETRY (from compressed,
 * through harmonic, to bell-like), tilted by BRIGHTNESS, combed by POSITION, each fading faster the higher it is
 * with DAMPING; they rise with the resonator's level and stay as a faint outline when it is quiet. The string
 * models draw their strings (STRINGS: three, slightly detuned) vibrating with that level. The exciter marks where it
 * plays: a mallet above the strike point, a bow across it, a breath of dots. The sounding note top right, the lane. */
static void scr_modal_draw(uint32_t now)
{
    static const char *const NN[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    mod_head();
    const float geo = M.el_res[0] / 100.f, bright = M.el_res[1] / 100.f, damp = M.el_res[2] / 100.f, pos = M.el_res[3] / 100.f;
    const float lvl = (M.el_mres < 0 ? 0 : M.el_mres > 100 ? 100 : M.el_mres) / 100.f;
    const int x0 = 4, x1 = W - 5, top = GT - 6, base = GB - 13;
    /* a hit: the exciter starts, or a new note while it plays; t: seconds since */
    const bool on = M.el_mexc > 8, cont = M.el_mexc > 2;   /* striking; bowing or blowing (quieter) */
    if ((on && !M.el_was) || (on && M.el_note != M.el_hnote)) { M.el_hit = now; M.el_hnote = M.el_note; }
    M.el_was = on;
    const float t = (float)(uint32_t)(now - M.el_hit) * 0.001f;
    const float punch = 1.f + 0.7f * __builtin_expf(-t * 14.f);            /* the attack overshoots */
    const float sus = (M.el_exc[0] > 0 || M.el_exc[1] > 0) && cont ? 0.75f : 0.f;   /* bow, blow: they keep it going */
    int cx, cy;                                     /* where the exciter touches the resonator */
    if (M.el_model == 0) {
        /* the partials: each its own envelope after a hit (the higher, the faster it dies), held up while bowed or
         * blown, shimmering a little while they sound */
        const float stiff = (geo - 0.3f) * 0.06f;
        float r[24], a[24], rmax = 1.f;
        int n = 0;
        for (int k = 1; k <= 24; k++) {
            float rk = (float)k * (1.f + stiff * (float)(k - 1));
            if (rk <= 0.2f || rk > 26.f) break;
            float comb = __builtin_fabsf(__builtin_sinf(3.14159f * (float)k * (0.08f + 0.42f * pos)));
            float tilt = __builtin_powf((float)k, -(1.5f - 1.4f * bright));
            r[n] = rk; a[n] = (0.2f + 0.8f * comb) * tilt; if (rk > rmax) rmax = rk; n++;
        }
        float amax = 1e-3f;
        for (int i = 0; i < n; i++) if (a[i] > amax) amax = a[i];
        /* the body the exciter plays: a post at the left, struck at its top, bowed across, blown into */
        cx = x0 + 9; cy = base - 14;
        gfx_line(x0, base + 1, x1, base + 1, T->line, false);
        gfx_rect(cx - 1, cy, 3, base - cy + 1, cont ? T->ink : T->dim);
        const int lx = x0 + 24, span = x1 - lx - 2, hmax = base - top;
        for (int i = 0; i < n; i++) {
            const float u = a[i] / amax;
            int x = lx + (int)((r[i] - 1.f) / (rmax > 1.f ? rmax - 1.f : 1.f) * (float)span);
            float env = __builtin_expf(-t * (0.35f + 3.5f * damp) * (0.5f + 0.18f * (float)i)) * punch;
            float e = env > sus ? env : sus;
            if (e < __builtin_sqrtf(lvl) * 0.6f) e = __builtin_sqrtf(lvl) * 0.6f;           /* what the meter hears */
            float shim = 1.f + 0.12f * e * __builtin_sinf((float)now * 0.018f * (1.f + 0.41f * (float)i));
            int hh = (int)(__builtin_sqrtf(u) * e * shim * (float)hmax);
            if (hh > hmax) hh = hmax;
            int ghost = 2 + (int)(__builtin_sqrtf(u) * 12.f);
            gfx_dither(x, base - ghost, 1, ghost, T->line);
            if (hh > 1) {
                const int w = u > 0.5f ? 2 : 1;
                gfx_rect(x, base - hh, w, hh, e > 0.9f ? T->accent : T->ink);
                gfx_rect(x - 1, base - hh - 1, w + 2, 2, T->accent);           /* a bright cap */
            }
        }
    } else {
        /* the strings: plucked into the shape of the strike (a triangle at the point), which melts into standing
         * waves that ring with the hit's envelope, or keep moving while bowed or blown */
        const int ns = M.el_model == 2 ? 3 : 1;
        const float ppos = 0.08f + 0.84f * pos;
        cx = x0 + (int)(ppos * (float)(x1 - x0));
        cy = ns == 1 ? (top + base) / 2 : top + 13;
        for (int s = 0; s < ns; s++) {
            const int yc = ns == 1 ? (top + base) / 2 : top + 13 + s * 10;
            float env = __builtin_expf(-t * (0.5f + 3.f * damp)) * punch;
            if (env < sus) env = sus;
            if (env < __builtin_sqrtf(lvl) * 0.6f) env = __builtin_sqrtf(lvl) * 0.6f;
            const float amp = env * (ns == 1 ? 17.f : 6.5f), ph = (float)now * 0.007f * (1.f + 0.021f * (float)s);
            const float pluck = __builtin_expf(-t * 9.f);                   /* the strike's shape, melting */
            int prev = yc;
            for (int x = x0; x <= x1; x++) {
                float u = (float)(x - x0) / (float)(x1 - x0), y = 0.f;
                for (int k = 1; k <= 6; k++) {
                    float w = __builtin_fabsf(__builtin_sinf(3.14159f * (float)k * ppos)) * __builtin_powf((float)k, -(1.7f - 1.2f * bright));
                    y += w * __builtin_sinf(3.14159f * (float)k * u) * __builtin_cosf(ph * (float)k * (1.f + 0.1f * damp));
                }
                float tri = u < ppos ? u / ppos : (1.f - u) / (1.f - ppos);
                y = y * (1.f - pluck) + tri * pluck;
                int yy = yc + (int)(y * amp);
                if (x > x0) gfx_line(x - 1, prev, x, yy, env > 0.9f ? T->accent : env > 0.05f ? T->ink : T->dim, false);
                prev = yy;
            }
            gfx_rect(x0 - 2, yc - 2, 2, 5, T->dim); gfx_rect(x1 + 1, yc - 2, 2, 5, T->dim);   /* the bridges */
        }
    }
    const uint16_t exc = on ? T->accent : T->dim;
    if (M.el_exc[2] > 0) {
        /* strike: a mallet on an arm, raised; it swings down at the hit, bounces off and settles back up */
        const float L = 13.f, up = 1.05f;                    /* the arm, its rest angle (rad) above the strike */
        float th = t < 0.035f ? 0.f : up * (1.f - __builtin_expf(-(t - 0.035f) * 9.f)) + 0.25f * __builtin_expf(-t * 5.f) * __builtin_sinf(t * 34.f);
        if (!on && t > 1.f) th = up;
        const float px = (float)cx + 9.f, py = (float)cy - 9.f;   /* the pivot: the arm reaches the point at 45 degrees */
        const float ph = 0.785f - th;
        const int hx = (int)(px - L * __builtin_cosf(ph)), hy = (int)(py + L * __builtin_sinf(ph));
        gfx_line((int)px, (int)py, hx, hy, T->dim, false);
        gfx_disc(hx, hy - 1, 0, 2, exc, false);
        if (t < 0.12f && on)                                  /* the impact */
            for (int k = -1; k <= 1; k++) gfx_line(cx + k * 3, cy - 3, cx + k * 6, cy - 6 - (k == 0 ? 2 : 0), T->accent, false);
    }
    if (M.el_exc[0] > 0) {
        /* bow: the stick and its hair across the point, drawn back and forth while it plays; rosin dust */
        const int yb = M.el_model == 0 ? cy + 7 : cy;
        const int stroke = cont ? (int)(9.f * __builtin_sinf((float)now * 0.0045f)) : 0, by = cont ? yb - 1 : yb - 6;
        const int bx = cx + stroke;
        const uint16_t exc = cont ? T->accent : T->dim;
        gfx_line(bx - 16, by, bx + 16, by, exc, false);                  /* the hair */
        gfx_line(bx - 16, by - 3, bx + 16, by - 2, T->dim, false);       /* the stick */
        gfx_rect(bx + 14, by - 3, 3, 4, T->dim);                         /* the frog */
        if (cont)
            for (int k = 0; k < 3; k++) {
                uint32_t h = (now / 50 + (uint32_t)k * 7u) * 2654435761u;
                gfx_px(cx - 3 + (int)(h >> 29), by - 2 - (int)((h >> 26) & 3u), T->accent);
            }
    }
    if (M.el_exc[1] > 0) {
        /* blow: a stream of breath flowing into the point, wavering; as long and as quick as the blow */
        const int yb = M.el_model == 0 ? cy + 3 : cy - 1;
        const int sx = M.el_model == 0 ? 0 : (cx - 30 < 0 ? 0 : cx - 30), sy = yb - (M.el_model == 0 ? 0 : 6);
        const int np = 5 + M.el_exc[1] / 12;
        for (int k = 0; k < np; k++) {
            float f = __builtin_fmodf((float)now * (cont ? 0.0016f : 0.0004f) + (float)k / (float)np, 1.f);
            float wob = __builtin_sinf(f * 11.f + (float)k * 1.7f) * (1.f + 2.f * f);
            int x = sx + (int)((float)(cx - 2 - sx) * f), y = sy + (int)((float)(yb - sy) * f + wob);
            const bool big = cont && f > 0.4f;
            gfx_rect(x, y, big ? 2 : 1, big ? 2 : 1, cont ? (f > 0.6f ? T->accent : T->ink) : T->dim);
        }
    }
    if (M.el_note >= 0) {
        char b[8];
        snprintf(b, sizeof b, "%s%d", NN[M.el_note % 12], M.el_note / 12 - 1);
        gfx_text(b, XR - gfx_text_w(b, 2), 11, T->accent, 2);
    }
    int ly = GB - 9;
    gfx_text("EL", 2, ly + 2, M.el_on ? T->dim : T->line, 1);
    if (!M.el_on) gfx_text("M", 12, ly + 2, T->warn, 1);
    for (int s = 0; s < 16; s++) {
        int x = 18 + s * 6;
        bool hh = euclid_hit(s, M.el_n, M.el_k, M.el_r), here = M.playing && s == M.step;
        if (hh) gfx_rect(x, ly, 5, 9, here ? T->accent : M.el_on ? T->ink : T->line);
        else if (here) gfx_frame(x, ly, 5, 9, T->accent);
        else gfx_rect(x + 2, ly + 4, 1, 1, T->line);
    }
    mod_foot();
}

/* LFO: the track's two LFOs, their outputs scrolling right to left (the newest at the right edge, a dot), each in its
 * half; an LFO that is off a flat dotted line */
static void scr_tlfo(void)
{
    mod_head();
    for (int k = 0; k < 2; k++) {
        const int top = GT - 4 + k * 26, h = 22, mid = top + h / 2, x0 = 12, w = W - 18;
        const uint16_t c = k ? T->ink : T->accent;
        gfx_text(k ? "2" : "1", 3, mid - 3, M.lf_on[k] ? c : T->line, 1);
        gfx_line(x0, mid, x0 + w, mid, T->line, true);
        if (!M.lf_on[k]) continue;
        int px = -1, py = 0;
        for (int i = 0; i < w; i++) {
            const int j = (M.lf_n - w + i) & 127, v = M.lf_h[k][j];
            const int y = mid - v * (h / 2) / 100;
            if (px >= 0) gfx_line(px, py, x0 + i, y, c, false);
            px = x0 + i; py = y;
        }
        gfx_disc(px, py, 0, 2, c, false);
    }
    mod_foot();
}

/* PERFORM: the eight tracks (muted ones struck out, each lighting as it plays), the fader between scenes A and B */
static void scr_perf(uint32_t now)
{
    static const char *const KIND[7] = { "---", "OSC", "SMP", "DRM", "BAS", "MOD", "BDS" };
    mod_head();
    const int top = GT - 4, tw = 17, th = 23;
    for (int s = 0; s < 8; s++) {
        const int x = 3 + s * 18, k = (M.pf_kinds >> (s * 3)) & 7;
        const bool mute = (M.pf_mutes >> s) & 1, hit = !mute && k && (int32_t)(now - M.pf_t[s]) < 120;
        char n[2] = { (char)('1' + s), 0 };
        if (hit) gfx_rect(x, top, tw, th, T->accent);
        else gfx_frame(x, top, tw, th, mute || !k ? T->line : T->dim);
        const uint16_t c = hit ? T->bg : mute || !k ? T->line : T->ink;
        gfx_text(n, x + (tw - gfx_text_w(n, 2)) / 2 + 1, top + 3, c, 2);
        gfx_text(KIND[k > 6 ? 0 : k], x + (tw - gfx_text_w(KIND[k > 6 ? 0 : k], 1)) / 2 + 1, top + 15, hit ? T->bg : mute ? T->line : T->dim, 1);
        if (mute) gfx_line(x + 2, top + th - 3, x + tw - 3, top + 2, T->dim, false);
    }
    /* the fader: A, its eighths, the part swept, the thumb, B */
    const int fy = top + th + 12, x0 = 14, x1 = W - 15, pos = x0 + (x1 - x0) * (M.pf_fader < 0 ? 0 : M.pf_fader > 1000 ? 1000 : M.pf_fader) / 1000;
    gfx_text("A", 4, fy - 2, M.pf_fader < 500 ? T->ink : T->dim, 1);
    gfx_text("B", XR - gfx_text_w("B", 1), fy - 2, M.pf_fader >= 500 ? T->ink : T->dim, 1);
    gfx_rect(x0, fy, x1 - x0, 1, T->line);
    for (int i = 0; i <= 8; i++) gfx_rect(x0 + (x1 - x0) * i / 8, fy - 2, 1, 5, T->line);
    if (pos > x0) gfx_rect(x0, fy - 1, pos - x0, 3, T->ink);
    gfx_rect(pos - 2, fy - 6, 5, 13, T->accent);
    if (M.pf_fill) {                                   /* FILL: a lit tag */
        gfx_rect(XR - 24, 11, 24, 9, T->accent);
        gfx_text("FILL", XR - 22, 13, T->bg, 1);
    }
    mod_foot();
}

/* TRACK FX: the slot's chain - its two inserts as boxes (the type, its three controls as bars), then its level,
 * pan and the two sends */
static void scr_tfx(void)
{
    static const char *const TYPE[6] = { "OFF", "DRIVE", "CRUSH", "FILTER", "CHORUS", "COMP" };
    static const char *const PL[6][3] = { { "", "", "" }, { "AMT", "TON", "MIX" }, { "BIT", "DWN", "MIX" },
                                          { "CUT", "RES", "MOD" }, { "RAT", "DEP", "MIX" }, { "AMT", "SPD", "MIX" } };
    mod_head();
    const int top = GT - 5;
    for (int k = 0; k < 2; k++) {
        const int x = 2 + k * 74, t = M.tf_type[k] < 0 || M.tf_type[k] > 5 ? 0 : M.tf_type[k];
        gfx_frame(x, top, 71, 30, t ? T->accent : T->line);
        char b[12]; snprintf(b, sizeof b, "%d %s", k + 1, TYPE[t]);
        gfx_text(b, x + 3, top + 3, t ? T->ink : T->dim, 1);
        if (!t) continue;
        for (int i = 0; i < 3; i++) {
            int y = top + 11 + i * 6, v = M.tf_p[k][i] < 0 ? 0 : M.tf_p[k][i] > 100 ? 100 : M.tf_p[k][i];
            gfx_text(PL[t][i], x + 3, y, T->dim, 1);
            gfx_rect(x + 20, y + 2, 46, 1, T->line);
            gfx_rect(x + 20, y + 1, v * 46 / 100 > 0 ? v * 46 / 100 : 1, 3, T->ink);
        }
        if (k == 0) gfx_text(">", 73, top + 12, T->dim, 1);
    }
    /* level, pan, the sends */
    const int y = top + 34;
    static const char *const L4[4] = { "LVL", "PAN", "REV", "DLY" };
    for (int i = 0; i < 4; i++) {
        const int x = 2 + i * 37;
        gfx_text(L4[i], x, y, T->dim, 1);
        gfx_rect(x, y + 8, 33, 1, T->line);
        if (i == 1) {
            int c = x + 16 + (M.tf_pan < -100 ? -100 : M.tf_pan > 100 ? 100 : M.tf_pan) * 16 / 100;
            gfx_rect(x + 16, y + 6, 1, 5, T->line);
            gfx_rect(c - 1, y + 6, 3, 5, T->accent);
        } else {
            int v = i == 0 ? M.tf_lvl * 100 / 150 : M.tf_snd[i - 2];
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            if (v) gfx_rect(x, y + 7, v * 33 / 100 > 0 ? v * 33 / 100 : 1, 3, i == 0 ? T->ink : T->accent);
        }
    }
    mod_foot();
}

/* STEPS: the page's 16 steps as cells - a trig filled, a lock a dot, a condition a bar under it, retrigs ticks,
 * past the length faint - the selected one framed, the one playing lit; each trig's velocity as a bar below */
static void scr_steps(void)
{
    mod_head();
    const int top = GT - 4, ch = 20, vt = top + ch + 6, vb = GB - 1;
    for (int i = 0; i < 16; i++) {
        const int x = 3 + i * 9, f = M.st_f[i];
        const bool trig = f & 1, past = f & 16, here = i == M.st_pos;
        if (past) { gfx_dither(x, top, 8, ch, T->line); continue; }
        if (trig) gfx_rect(x, top, 8, ch, here ? T->accent : T->ink);
        else { gfx_frame(x, top, 8, ch, here ? T->accent : T->line); if (here) gfx_rect(x + 2, top + 2, 4, ch - 4, T->accent); }
        if (i % 4 == 0) gfx_rect(x, top + ch + 2, 8, 1, T->dim);         /* the beats */
        if (f & 2) gfx_rect(x + 5, top + 2, 2, 2, trig ? T->bg : T->accent);   /* a lock */
        if (f & 4) gfx_rect(x + 1, top + ch - 3, 6, 1, trig ? T->bg : T->accent);   /* a condition */
        if (f & 8) for (int k = 0; k < 3; k++) gfx_px(x + 1 + k * 2, top + ch / 2, trig ? T->bg : T->ink);   /* retrigs */
        if (i == M.st_sel) gfx_frame(x - 1, top - 1, 10, ch + 2, T->accent);
        if (trig) {
            int h = (vb - vt) * (M.st_v[i] > 100 ? 100 : M.st_v[i]) / 100;
            gfx_rect(x + 2, vb - h, 4, h + 1, i == M.st_sel ? T->accent : T->dim);
        } else gfx_rect(x + 3, vb, 2, 1, T->line);
    }
    mod_foot();
}

/* ---------------------------------------------------------------- PLAY: the wave lane - preset, chords, pattern */
static void scr_play(uint32_t now)
{
    static const char *const MODE[5] = { "CHORD", "ARP", "BASS", "SHIFT", "MARBLES" };
    char b[40];
    snprintf(b, sizeof b, "%s  %s  OCT %+d", M.p_group, MODE[M.p_mode % 5], M.p_oct);
    mod_head_text(M.w_name, b);
    /* chord pads: the bar's chord framed, lit while notes sound; the names come from the page */
    char ch[4][8] = {{0}};
    for (int i = 0, k = 0, j = 0; M.chords[k] && i < 4; k++) {
        if (M.chords[k] == '|') { i++; j = 0; continue; }
        if (j < 7) ch[i][j++] = M.chords[k];
    }
    int cur = M.bar & 3, sc = 2;   /* one size for all four: 2x if every name fits a pad */
    for (int i = 0; i < 4; i++) if (gfx_text_w(ch[i], 2) > 31) sc = 1;
    for (int i = 0; i < 4; i++) {
        int x = i * 37 + 1, w = 35, y = 34, h = 24;
        bool now_ = M.playing && i == cur, lit = now_ && M.w_held > 0 && M.p_on;
        if (lit) { gfx_rect(x, y, w, h, T->surf); gfx_dither(x, y, w, h, T->line); gfx_frame(x, y, w, h, T->accent); }
        else gfx_frame(x, y, w, h, now_ ? T->dim : T->line);
        gfx_text(ch[i], x + w / 2 - (gfx_text_w(ch[i], sc) >> 1), y + h / 2 - (sc == 2 ? 4 : 2), lit ? T->accent : now_ ? T->ink : T->dim, sc);
    }
    /* the lane's Euclid pattern, playhead in the accent */
    gfx_text("WV", 2, 70, M.p_on ? T->dim : T->line, 1);
    if (!M.p_on) gfx_text("M", 12, 70, T->warn, 1);
    for (int s = 0; s < 16; s++) {
        int x = 18 + s * 6, y = 64, n = M.p_steps, k = M.p_hits;
        bool h = false;
        if (n > 0 && k > 0) { int i = ((s + M.p_rot) % n + n) % n; h = (i * k) % n < k; }
        bool here = M.playing && s == M.step;
        if (h) gfx_rect(x, y, 5, 17, here ? T->accent : M.p_on ? T->ink : T->line);
        else if (here) gfx_frame(x, y, 5, 17, T->accent);
        else gfx_rect(x + 2, y + 8, 1, 1, T->line);
    }
    snprintf(b, sizeof b, "%d/%d", M.p_hits, M.p_steps);
    gfx_text(b, XR - gfx_text_w(b, 1), 70, T->dim, 1);
    char o[8], g[8], v[8];
    snprintf(o, sizeof o, "%+d", M.p_oct); snprintf(g, sizeof g, "%d.%d", M.e_gate10 / 10, M.e_gate10 % 10);
    snprintf(v, sizeof v, "%+d", M.p_vol / 10);
    static const char *const MS[5] = { "CHD", "ARP", "BAS", "SHF", "MRB" };
    ui_footer("MOD", MS[M.p_mode % 5], "OCT", o, "GATE", g, "VOL", v);
}

/* ---------------------------------------------------------------- shared head and foot of the module screens */
static int mod_head(void) { return mod_head_text(M.m_title, M.m_sub); }
static void mod_foot(void) { ui_footer(M.m_fl[0], M.m_fv[0], M.m_fl[1], M.m_fv[1], M.m_fl[2], M.m_fv[2], M.m_fl[3], M.m_fv[3]); }

/* SHIFT: the 16 register bits as LEDs (the loop length lit), then the last 16 notes as bars */
static void scr_shift(void)
{
    mod_head();
    for (int i = 0; i < 16; i++) {
        int x = 3 + i * 9, bit = 15 - i;                      /* bit 15 left, bit 0 (the output) right */
        bool in = bit < M.sh_len, on = (M.sh_bits >> bit) & 1;
        if (!in) { gfx_rect(x + 3, GT + 3, 1, 1, T->line); continue; }
        if (on) gfx_rect(x, GT, 7, 7, bit == 0 ? T->accent : T->ink);
        else gfx_frame(x, GT, 7, 7, T->line);
    }
    int mx = 1;
    for (int i = 0; i < 16; i++) if (M.sh_hist[i] > mx) mx = M.sh_hist[i];
    for (int i = 0; i < 16; i++) {
        if (M.sh_hist[i] < 0) continue;
        int h = 2 + M.sh_hist[i] * (GB - GT - 14) / (mx < 12 ? 12 : mx), x = 3 + i * 9;
        for (int j = 0; j < h; j += 2) gfx_rect(x, GB - j, 7, 1, i == 15 ? T->accent : (j + 2 >= h ? T->ink : T->dim));
    }
    mod_foot();
}

/* MARBLES: X1 (ink) and X3 (dim) as dots over the last 32 steps, T1 and T3 as gate rows */
static void scr_marbles(void)
{
    mod_head();
    for (int i = 1; i < 4; i++) gfx_line(2 + i * (W - 4) / 4, GT, 2 + i * (W - 4) / 4, GB, T->line, true);
    const int xb = GB - 14;                                   /* X zone floor; the gate rows below it */
    int n = M.mb_n < 32 ? M.mb_n : 32;
    for (int k = 0; k < n; k++) {
        int i = (M.mb_n - n + k) & 31, x = 3 + (32 - n + k) * (W - 8) / 32;
        bool last = k == n - 1;
        int y1 = xb - M.mb_x1[i] * (xb - GT) / 255, y3 = xb - M.mb_x3[i] * (xb - GT) / 255;
        gfx_rect(x, y3, 2, 2, T->dim);
        gfx_rect(x, y1, 3, 3, last ? T->accent : T->ink);
        if (M.mb_t[i] & 1) gfx_rect(x, xb + 6, 3, 3, last ? T->accent : T->ink);
        if (M.mb_t[i] & 2) gfx_rect(x, xb + 11, 3, 3, T->dim);
    }
    mod_foot();
}

/* TIDES: 1 or 2 cycles of the four outputs (rendered by the page with a second Tides) as round LEDs over the
 * FILTER screen's faint matrix, one colour each (the footer's column colours; distinct fallbacks on single-hue
 * themes), output 1 on top */
#define TD_SPAN 128                  /* values across the width: 1 or 2 cycles, rendered by the page */
#define TD_EVERY 2                   /* an LED on every 2nd one */
static void scr_tides(void)
{
    mod_head();
    const int top = GT, bot = GB, cy = (top + bot) / 2;
    const int hue[4] = { 0, 1, 2, 3 };
    uint16_t col[4];
    distinct_colours(col, hue, 4);
    for (int c = 0; c < NCOL; c++)
        for (int y = bot; y >= top; y -= 4) gfx_px(4 + c * 4, y, T->line);
    gfx_line(2, cy, W - 3, cy, T->line, true);
    /* the last TD_SPAN values over the width, an LED on every TD_EVERY-th one (counted from the start of
     * the stream; the page pushes TD_SPAN at a time, so the LEDs stay in fixed columns) */
    for (int ch = 3; ch >= 0; ch--)
        for (int x = 0; x < TD_SPAN; x++) {
            int n = M.td_n - TD_SPAN + x;
            if (n & (TD_EVERY - 1)) continue;
            int y = cy - M.td[ch][n & 127] * (bot - top - 4) / 2 / 64;
            led_round(3 + x * (W - 7) / TD_SPAN, y, col[ch]);
        }
    mod_foot();
}

/* BEADS: the grain cloud - where (TIME) and how wide (SIZE) it reads in the buffer, how dense (DENSITY),
 * pitch as the dots' height; FREEZE as a band; input and output levels at the right */
static void scr_beads(uint32_t now)
{
    mod_head();
    const int x0 = 2, w = W - 30, top = GT, bot = GB;
    gfx_line(x0, bot + 1, x0 + w, bot + 1, T->line, false);
    int cx = x0 + w - M.b_time * w / 100;                       /* TIME: right = now, left = the past */
    int half = 2 + M.b_size * 30 / 100;
    gfx_line(cx, top, cx, bot, T->line, true);
    if (M.b_freeze) gfx_dither(x0, top, w, bot - top, T->line);
    int dens = M.b_dens > 50 ? M.b_dens - 50 : 50 - M.b_dens;  /* noon: none; both sides: more grains */
    int count = dens * 50 / 50;
    uint32_t h = (now / 60) * 2654435761u;
    int py = bot - (bot - top) * M.b_pitch / 100;
    for (int i = 0; i < count && M.playing; i++) {
        h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
        int x = cx - half + (int)(h % (uint32_t)(2 * half + 1));
        int y = py - 7 + (int)((h >> 9) % 15);
        if (x < x0 || x > x0 + w || y < top || y > bot) continue;
        gfx_rect(x, y, 2, 2, (h >> 20) & 3 ? T->ink : T->accent);
    }
    /* levels: in (dim), out (accent) */
    int hi = (bot - top) * M.b_in / 100, ho = (bot - top) * M.b_out / 100;
    gfx_rect(W - 20, bot - hi, 5, hi + 1, T->dim);
    gfx_rect(W - 10, bot - ho, 5, ho + 1, T->accent);
    gfx_text("I", W - 19, top - 7, T->dim, 1); gfx_text("O", W - 9, top - 7, T->dim, 1);
    mod_foot();
}

/* MATRIX: the slots in use, one row each: SOURCE>DEST, then the amount as a bipolar LED bar from the
 * centre (round LEDs on the 4 px pitch, as on FILTER). The slot in focus is bright, the others step darker
 * the further they are from it. */
static void scr_matrix(void)
{
    mod_head();
    if (M.mx_n == 0) { gfx_text("NO SLOT IN USE", 4, 60, T->dim, 1); mod_foot(); return; }
    for (int r = 0; r < M.mx_n && r < 6; r++) {
        int y = GT + 3 + r * 8, d = r > M.mx_focus ? r - M.mx_focus : M.mx_focus - r;
        uint16_t col = d == 0 ? T->ink : d <= 2 ? T->dim : T->line;
        gfx_text(M.mx_txt[r], 4, y - 2, col, 1);
        /* 25 LEDs from x 60 to 156, centre at 108 */
        /* square-root scale so small amounts still light an LED or two */
        int mag = M.mx_amt[r] < 0 ? -M.mx_amt[r] : M.mx_amt[r];
        int lit = mag ? (int)(__builtin_sqrtf((float)mag / 1000.f) * 10.f + 0.5f) : 0;
        if (mag && lit < 1) lit = 1;
        if (M.mx_amt[r] < 0) lit = -lit;
        for (int i = -10; i <= 10; i++) {                      /* 21 LEDs, centre at x 104 */
            int x = 104 + i * 4;
            bool on = lit >= 0 ? (i >= 0 && i <= lit) : (i <= 0 && i >= lit);
            if (on) led_round(x, y, i == lit ? (d == 0 ? T->accent : col) : col);
            else gfx_px(x, y, i == 0 ? col : T->line);
        }
    }
    mod_foot();
}

/* SAMPLER: the whole sample as an LED waveform (a dotted bar every 2 px, mirrored around the centre); the region
 * START..END lit, the rest faint; in SLICE mode the slice edges dotted and the slice last hit bright; each playing
 * voice a line in the accent. Under it the sampler's Euclidean lane, as on PLAY. Armed / recording: the bar count
 * and the record progress over the waveform. */
static void scr_sampler(uint32_t now)
{
    mod_head();
    const int x0 = 2, cols = W - 4, top = GT, bot = GB - 14, mid = (top + bot) / 2, half = (bot - top) / 2;
    int xs = x0 + M.s_start * (cols - 1) / 1000, xe = x0 + M.s_end * (cols - 1) / 1000;
    if (xe < xs) { int t = xs; xs = xe; xe = t; }
    int n = M.s_nb < 1 ? 1 : M.s_nb;
    #define BX(i) (x0 + M.s_b[i] * (cols - 1) / 1000)
    if (M.s_nb >= 1) { xs = BX(0); xe = BX(n); }
    int ls = M.s_mode == 1 && M.s_last >= 0 ? M.s_last % n : -1;
    int la = xs, lb = xe;                                       /* the bright span */
    if (ls >= 0 && M.s_nb >= 1) { la = BX(ls); lb = BX(ls + 1); }
    if (M.s_rec != 2 && M.s_len > 0) {
        for (int x = x0; x < x0 + cols; x += 2) {
            int h = M.s_ov[x - x0] * half / 255;
            bool in = x >= xs && x <= xe, br = in && x >= la && x <= lb;
            uint16_t col = !in ? T->line : br ? T->ink : T->dim;
            gfx_px(x, mid, in ? T->dim : T->line);
            for (int y = 2; y <= h; y += 2) { gfx_px(x, mid - y, col); gfx_px(x, mid + y, col); }
        }
        if (M.s_mode == 1)
            for (int k = 1; k < n; k++) {                       /* slice edges: dotted, a tick on top */
                int x = M.s_nb >= 1 ? BX(k) : xs + (xe - xs) * k / n;
                for (int y = top + 3; y <= bot; y += 4) gfx_px(x, y, T->line);
                gfx_rect(x, top, 1, 2, k == ls || k == ls + 1 ? T->ink : T->dim);
            }
        /* region edges: a bar with a flag, in the second colour */
        gfx_line(xs, top, xs, bot, tk(1), true); gfx_rect(xs, top, 3, 2, tk(1));
        gfx_line(xe, top, xe, bot, tk(1), true); gfx_rect(xe - 2, top, 3, 2, tk(1));
        for (int v = 0; v < 4; v++)
            if (M.s_pos[v] >= 0) { int x = x0 + M.s_pos[v] * (cols - 1) / 1000; gfx_rect(x, top, 1, bot - top + 1, T->accent); }
    } else if (M.s_rec != 2) gfx_text(M.s_len < 0 ? "PRESS PLAY" : "EMPTY - LOAD OR RESAMPLE", 4, mid - 2, T->dim, 1);
    if (M.s_rec == 1) {                                         /* armed: waits for the downbeat */
        if ((now / 250) & 1) { gfx_rect(W / 2 - 22, mid - 6, 44, 13, T->bg); gfx_frame(W / 2 - 22, mid - 6, 44, 13, T->warn); gfx_text("ARMED", W / 2 - 9, mid - 2, T->warn, 1); }
    } else if (M.s_rec == 2) {                                  /* recording: progress as LEDs */
        gfx_text("RESAMPLING", 4, top + 2, T->accent, 1);
        int lit = M.s_prog * (cols / 4) / 1000;
        for (int i = 0; i < cols / 4; i++) gfx_rect(x0 + i * 4, mid - 3, 3, 7, i < lit ? T->accent : T->line);
        if ((now / 300) & 1) gfx_rect(W - 9, top + 2, 5, 5, T->accent);
    }
    /* its lane */
    int ly = GB - 9;
    gfx_text("SM", 2, ly + 2, M.s_on ? T->dim : T->line, 1);
    if (!M.s_on) gfx_text("M", 12, ly + 2, T->warn, 1);
    for (int s = 0; s < 16; s++) {
        int x = 18 + s * 6, nn = M.s_steps, k = M.s_hits;
        bool h = false;
        if (nn > 0 && k > 0) { int i = ((s + M.s_rot) % nn + nn) % nn; h = (i * k) % nn < k; }
        bool here = M.playing && s == M.step;
        if (h) gfx_rect(x, ly, 5, 9, here ? T->accent : M.s_on ? T->ink : T->line);
        else if (here) gfx_frame(x, ly, 5, 9, T->accent);
        else gfx_rect(x + 2, ly + 4, 1, 1, T->line);
    }
    char b[12];
    snprintf(b, sizeof b, "%d/%d", M.s_hits, M.s_steps);
    gfx_text(b, XR - gfx_text_w(b, 1), ly + 2, T->dim, 1);
    mod_foot();
}

/* ---------------------------------------------------------------- splash: a terminal boot log
 * Lines type on at the cursor (a blinking block in the accent), OK tags in the third colour, the prompt in
 * the accent; the log scrolls once it fills the screen, then the first page appears. */
enum { TERM_MS = 4300, TERM_CPS = 100 };     /* total time, characters typed per second */
static const char *const TERM[] = {
    "PYOKO",                                   /* line 0: 2x, then the name in kana */
    "",
    "> MEM 4096K ............... OK",
    "> GFX 600X450 AMOLED X4 ... OK",
    "> AUDIO 44.1K / 32 ........ OK",
    "> OSC440  16 VOICES ....... OK",
    "> SST-FILTERS  2 X 27 ..... OK",
    "> MARBLES  TIDES  BEADS ... OK",
    "> SP-303 VINYL MR2 ........ OK",
    "> EUCLID  WAVE + SAMPLER .. OK",
    "> SAMPLER  RAM ............ OK",
    "",
    "READY.",
    "> ",
};
enum { TERM_N = sizeof(TERM) / sizeof(TERM[0]) };
/* ぴょこ (pyoko) as 9 x 9 pixel kana, one row per uint16 (bit 8 = left); the small yo sits low and narrow */
static const uint16_t KANA[3][9] = {
    { 0x002, 0x1C5, 0x04A, 0x08C, 0x08A, 0x109, 0x110, 0x110, 0x0E0 },   /* ぴ */
    { 0x000, 0x000, 0x000, 0x040, 0x070, 0x040, 0x070, 0x0D0, 0x0E8 },   /* ょ */
    { 0x0FC, 0x004, 0x000, 0x000, 0x000, 0x100, 0x100, 0x0FE, 0x000 },   /* こ */
};
static const uint8_t KANA_W[3] = { 9, 6, 8 };
static int kana(int x, int y, uint16_t col)
{
    for (int g = 0; g < 3; g++) {
        for (int r = 0; r < 9; r++)
            for (int b = 0; b < 9; b++)
                if (KANA[g][r] >> (8 - b) & 1) gfx_px(x + b, y + r, col);
        x += KANA_W[g] + 2;
    }
    return x;
}
static void scr_term(uint32_t bt)
{
    gfx_rect(0, 0, W, H, T->bg);
    /* how many characters have been typed, line by line (blank lines take a beat) */
    int budget = (int)(bt * TERM_CPS / 1000), line = 0, col = 0;
    while (line < TERM_N) {
        int len = (int)strlen(TERM[line]) + 3;           /* +3: the pause at the end of a line */
        if (budget < len) { col = budget; break; }
        budget -= len; line++;
    }
    int last = line < TERM_N ? line : TERM_N - 1;
    const int lh = 7, rows = 15;
    int first = last - rows + 1 < 0 ? 0 : last - rows + 1;
    int cx = 2, cy = 2;
    for (int l = first; l <= last; l++) {
        const char *s = TERM[l];
        int n = l < line ? (int)strlen(s) : col;
        if (n > (int)strlen(s)) n = (int)strlen(s);
        int y = 3 + (l - first) * lh, x = 3;
        for (int i = 0; i < n; i++) {
            char ch[2] = { s[i], 0 };
            uint16_t c = T->ink;
            if (l == 0) { x = gfx_text(ch, x, y, T->ink, 2); continue; }
            else if (s[0] == '>' && i == 0) c = T->accent;
            else if (i >= 2 && s[i - 1] == ' ' && s[i] == 'O' && s[i + 1] == 'K') c = tk(2);
            else if (i >= 1 && s[i - 1] == 'O' && s[i] == 'K') c = tk(2);
            else if (s[i] == '.') c = T->line;
            else if (s[0] == '>') c = T->dim;
            x = gfx_text(ch, x, y, c, 1);
        }
        if (l == 0 && l < line) x = kana(x + 6, y + 1, T->accent);   /* the name, once typed */
        cx = x; cy = y;
    }
    /* the cursor: a 4x5 block, blinking at 3 Hz (solid while typing) */
    bool typing = line < TERM_N && col > 0;
    if (typing || (bt / 160) % 2 == 0) gfx_rect(cx + 1, cy, 3, 5, T->accent);
}

/* ---------------------------------------------------------------- popups */
static int32_t pop_progress(uint32_t now)
{
    int32_t since = (int32_t)(now - (uint32_t)M.pop_last);
    const int32_t hold = M.pop == POP_FL_MSG ? 1900 : HOLD_MS;      /* a message stays to be read */
    if (since < hold) {
        int32_t d = (int32_t)(now - (uint32_t)M.pop_t0);
        d = d < 0 ? 0 : d > ENTER_MS ? ENTER_MS : d;
        return ui_ease_out(d * 32768 / ENTER_MS);
    }
    int32_t d = since - hold;
    return d >= EXIT_MS ? -1 : 32768 - ui_ease_in(d * 32768 / EXIT_MS);
}

static int32_t disp = -1;
static void overlay(uint32_t now, int32_t dt)
{
    if (M.pop == POP_OFF) return;
    int32_t p = pop_progress(now);
    if (p < 0) { M.pop = POP_OFF; return; }
    if (p == 0) return;
    gfx_clip(0, 8, (W * p + 16384) >> 15, FOOT_Y);
    int ox = (6 * (32768 - p) + 16384) >> 15;
    char b[32];
    gfx_rect(0, 8, W, FOOT_Y - 8, T->bg);
    if (M.pop == POP_FL_MSG) {                         /* a message: its title, a line as big as fits, a line under it */
        gfx_text(M.kname, 6 + ox, 13, T->dim, 1);
        int sc = 3; while (sc > 1 && 6 + gfx_text_w(M.msg, sc) > W - 4) sc--;
        gfx_text(M.msg, 6 + ox, 23, T->ink, sc);
        const int y2 = 23 + 5 * sc + 6;
        gfx_text(M.msg2, 6 + ox, y2, T->accent, 1);
        if (M.msg_cnt > 0) {                           /* where it is among its kind: cells, or a bar for many */
            const int y = y2 + 14, w = W - 12;
            if (M.msg_cnt <= 32) {
                const int cw = w / M.msg_cnt > 9 ? 9 : w / M.msg_cnt;
                for (int i = 0; i < M.msg_cnt; i++)
                    gfx_rect(6 + ox + i * cw, y, cw - 2 > 1 ? cw - 2 : 1, 5, i == M.msg_idx ? T->accent : T->line);
            } else {
                gfx_rect(6 + ox, y + 2, w, 1, T->line);
                const int x = 6 + ox + (w - 3) * M.msg_idx / (M.msg_cnt - 1);
                gfx_rect(x, y, 3, 5, T->accent);
            }
        }
    } else if (M.pop == POP_FL_MODEL) {                       /* like the effect popup: number, name, "MODEL n OF m", dots */
        snprintf(b, sizeof b, "%d", M.filter + 1);
        int nx = 6 + gfx_text_w(b, 9) + 6;
        gfx_text(b, 6 + ox, 16, tk(1), 9);
        int sc = 3; while (sc > 1 && nx + gfx_text_w(M.fam, sc) > W - 4) sc--;
        gfx_text(M.fam, nx + ox, 17, T->ink, sc);
        gfx_text(M.var, nx + ox, 17 + 5 * sc + 4, T->dim, 1);
        snprintf(b, sizeof b, "MODEL %d OF %d", M.filter + 1, M.nfilt); gfx_text(b, nx + ox, 50, T->dim, 1);
        /* all the models as cells, 9 per row, under the name */
        for (int i = 0; i < M.nfilt; i++)
            gfx_rect(6 + ox + (i % 27) * 5, 76 + (i / 27) * 6, 4, 4, i == M.filter ? T->accent : i < M.filter ? T->dim : T->line);
    } else {                                        /* knob: ring of 24 dots, name, big value with unit */
        int v = M.kpos;
        if (disp < 0) disp = v;
        else { int32_t s = (v - disp) * (dt > 50 ? 50 : dt) / 140; disp = s ? disp + s : v; }
        for (int i = 0; i < 24; i++) {
            int x, y; gfx_ring_pt(30 + ox, 40, 19, 24, 24576, 49152, i, &x, &y);
            gfx_rect(x - 1, y - 1, 2, 2, i * 4096 <= disp * 23 ? T->accent : T->line);
        }
        gfx_text(M.kname, 62 + ox, 13, T->dim, 1);
        int sc = 6, len = (int)strlen(M.kval);
        while (sc > 1 && 62 + len * 4 * sc + 1 + gfx_text_w(M.kunit, 1) > W - 2) sc--;
        int e = gfx_text(M.kval, 62 + ox, 22, T->ink, sc);
        gfx_text(M.kunit, e + 1, 22 + 5 * sc - 6, T->dim, 1);
    }
    gfx_clip(0, 0, W, H);
}

/* phosphor afterglow, as ui.c */
static void afterglow(void)
{
#define BE(c) ((uint16_t)(((c) >> 8) | ((c) << 8)))
    const uint16_t ink = BE(T->ink), acc = BE(T->accent), bg = BE(T->bg), dim = BE(T->dim), line = BE(T->line);
    for (int q = 0; q < W * H / 4; q++) {
        uint16_t *p = fb + q * 4;
        unsigned g = glow[q], ng = 0;
        if (!g) {
            for (int k = 0; k < 4; k++) if (p[k] == ink || p[k] == acc) ng |= 3u << (k * 2);
        } else for (int k = 0; k < 4; k++) {
            unsigned c = p[k], v = g >> (k * 2) & 3;
            if (c == ink || c == acc) v = 3;
            else if (v && c == bg) { p[k] = v > 1 ? dim : line; v--; }
            else v = 0;
            ng |= v << (k * 2);
        }
        glow[q] = (uint8_t)ng;
    }
#undef BE
}

/* ---------------------------------------------------------------- API */
API void scr_init(void)
{
    memset(&M, 0, sizeof M);
    M.theme_drawn = -1; M.bpm = 120; M.nfilt = 1; M.bars_per = 4; M.sweep = 1; M.res = 65; M.env = 100;
    M.fc = 440; M.boot_on = 1; M.sel = 1; M.v_on = 1; M.v_comp = 64; M.p_on = 1; M.p_steps = 16; M.e_focus = 1;
    strcpy(M.chords, "AM|F|C|G");
    for (int i = 0; i < 16; i++) M.bs_note[i] = -1;
    M.el_note = -1;
    M.bs_cur = -1;
    strcpy(M.fam, "PYOKO");
}
API uint16_t *scr_fb(void) { return fb; }
API int scr_w(void) { return W; }
API int scr_ncol(void) { return NCOL; }
API int scr_gh(void) { return GH; }
API int scr_h(void) { return H; }
API char *scr_buf(void) { return sbuf; }
API uint8_t *scr_spec(void) { return M.spec; }
API int8_t *scr_wpts(void) { return M.w_pts; }
API int8_t *scr_lpts(void) { return M.l_pts; }
API uint8_t *scr_wspec(void) { return M.w_spec; }
API uint8_t *scr_resp(int i) { return M.resp[i & 1]; }
API void scr_wlane(int n, int k, int r) { M.p_steps = n; M.p_hits = k; M.p_rot = r; }
/* module screens: text slots 0 title, 1 subtitle, 2..5 footer labels, 6..9 footer values (from sbuf) */
API uint8_t *scr_smp_ov(void) { return M.s_ov; }
API int scr_smp_cols(void) { return W - 4; }
API void scr_smp_state(int len, int start, int end, int slices, int mode, int last, int rec, int prog)
{ M.s_len = len; M.s_start = start; M.s_end = end; M.s_slices = slices; M.s_mode = mode; M.s_last = last; M.s_rec = rec; M.s_prog = prog; }
API void scr_smp_pos(int a, int b, int c, int d) { M.s_pos[0] = a; M.s_pos[1] = b; M.s_pos[2] = c; M.s_pos[3] = d; }
API int16_t *scr_smp_bounds(int n) { M.s_nb = n < 0 ? 0 : (n > 16 ? 16 : n); return M.s_b; }
API void scr_smp_lane(int n, int k, int r, int on) { M.s_steps = n; M.s_hits = k; M.s_rot = r; M.s_on = on; }
/* one footer cell: sbuf = "LABEL|VALUE" */
API void scr_foot(int i)
{
    if (i < 0 || i > 7) return;
    const char *bar = strchr(sbuf, '|');
    size_t nl = bar ? (size_t)(bar - sbuf) : strlen(sbuf);
    if (nl > 5) nl = 5;
    memcpy(M.f_l[i], sbuf, nl); M.f_l[i][nl] = 0;
    strncpy(M.f_v[i], bar ? bar + 1 : "", 7); M.f_v[i][7] = 0;
}
API void scr_mtext(int slot)
{
    char *d = slot == 0 ? M.m_title : slot == 1 ? M.m_sub : slot < 6 ? M.m_fl[slot - 2] : M.m_fv[(slot - 6) & 3];
    size_t n = slot == 0 ? sizeof M.m_title : slot == 1 ? sizeof M.m_sub : slot < 6 ? sizeof M.m_fl[0] : sizeof M.m_fv[0];
    strncpy(d, sbuf, n - 1); d[n - 1] = 0;
}
API void scr_mx_row(int r, int amt) { if (r >= 0 && r < 7) { M.mx_amt[r] = amt; strncpy(M.mx_txt[r], sbuf, 15); M.mx_txt[r][15] = 0; } }
API void scr_mx_count(int n, int focus) { M.mx_n = n; M.mx_focus = focus; }
API void scr_shift_state(int bits, int len) { M.sh_bits = (uint16_t)bits; M.sh_len = len; }
API int8_t *scr_shift_hist(void) { return M.sh_hist; }
API void scr_marbles_push(int t, int x1, int x3) { int i = M.mb_n & 31; M.mb_t[i] = (uint8_t)t; M.mb_x1[i] = (uint8_t)x1; M.mb_x3[i] = (uint8_t)x3; M.mb_n++; }
API void scr_tides_push(int a, int b, int c, int d) { int i = M.td_n & 127; M.td[0][i] = (int8_t)a; M.td[1][i] = (int8_t)b; M.td[2][i] = (int8_t)c; M.td[3][i] = (int8_t)d; M.td_n++; }
API void scr_drum(int v, int n, int k, int r, int on, int model)
{ if (v < 0 || v > 3) return; M.dr_n[v] = n; M.dr_k[v] = k; M.dr_r[v] = r; M.dr_on[v] = on; M.dr_model[v] = model; }
API void scr_drum_hit(int v, uint32_t now) { if (v >= 0 && v < 4) M.dr_t[v] = now; }
/* PERFORM: mutes (bit s: track s + 1), fill, the fader 0..1000, each track's machine (3 bits a track); a track's trig */
API void scr_perf_state(int mutes, int fill, int fader, int kinds) { M.pf_mutes = mutes; M.pf_fill = fill; M.pf_fader = fader; M.pf_kinds = kinds; }
API void scr_perf_hit(int s, uint32_t now) { if (s >= 0 && s < 8) M.pf_t[s] = now; }
/* the message popup: its title (scr_str 2), its line (12) and the line under it (13) set first; where it is among
 * count of its kind (count 0: none shown) */
API void scr_msg(int idx, int count, uint32_t now)
{
    M.msg_idx = idx; M.msg_cnt = count;
    if (M.pop == POP_FL_MSG) M.pop_last = (int)now;
    else { M.pop = POP_FL_MSG; M.pop_t0 = M.pop_last = (int)now; }
}
API void scr_drum_sel(int v) { M.dr_sel = v; }
API void scr_bass_lane(int n, int k, int r, int on) { M.bs_n = n; M.bs_k = k; M.bs_r = r; M.bs_on = on; }
API void scr_modal(int model, int bow, int blow, int strike, int geo, int bright, int damp, int pos, int space)
{ M.el_model = model; M.el_exc[0] = bow; M.el_exc[1] = blow; M.el_exc[2] = strike;
  M.el_res[0] = geo; M.el_res[1] = bright; M.el_res[2] = damp; M.el_res[3] = pos; M.el_res[4] = space; }
API void scr_modal_lane(int n, int k, int r, int on) { M.el_n = n; M.el_k = k; M.el_r = r; M.el_on = on; }
API void scr_modal_live(int note, int exc, int res) { M.el_note = note; M.el_mexc = exc; M.el_mres = res; }
API void scr_tfx_ins(int k, int type, int a, int b, int c)
{ if (k < 0 || k > 1) return; M.tf_type[k] = type; M.tf_p[k][0] = a; M.tf_p[k][1] = b; M.tf_p[k][2] = c; }
API uint8_t *scr_step_flags(void) { return M.st_f; }
API void scr_lfo_push(int a, int b, int on1, int on2)
{ int i = M.lf_n & 127; M.lf_h[0][i] = (int8_t)a; M.lf_h[1][i] = (int8_t)b; M.lf_n++; M.lf_on[0] = on1; M.lf_on[1] = on2; }
API uint8_t *scr_step_vel(void) { return M.st_v; }
API void scr_steps_at(int sel, int pos) { M.st_sel = sel; M.st_pos = pos; }
API void scr_tfx_mix(int level, int pan, int sa, int sb) { M.tf_lvl = level; M.tf_pan = pan; M.tf_snd[0] = sa; M.tf_snd[1] = sb; }
API void scr_bass_step(int step, int note) { M.bs_note[step & 15] = (int8_t)(note < 0 || note > 127 ? -1 : note); }
API void scr_bass_cur(int note) { M.bs_cur = note; }
API void scr_beads_state(int time, int size, int dens, int pitch, int freeze, int in, int out)
{ M.b_time = time; M.b_size = size; M.b_dens = dens; M.b_pitch = pitch; M.b_freeze = freeze; M.b_in = in; M.b_out = out; }
/* envelope i: attack, decay, release in ms, sustain in % */
API void scr_envs(int i, int a, int d, int s, int r) { if (i < 0 || i > 2) return; M.e_a[i] = a; M.e_d[i] = d; M.e_s[i] = s; M.e_r[i] = r; }
API void scr_env_mode(int i, int ppg) { if (i >= 0 && i < 3) M.e_ppg[i] = ppg; }
API void scr_env_live(int i, int lv) { if (i >= 0 && i < 3) M.e_lv[i] = lv; }
API void scr_env_focus(int i) { M.e_focus = i < 0 ? 0 : i % 3; }
API int scr_n_themes(void) { return N_THEMES; }
API const char *scr_theme_name(int i) { return THEMES[(unsigned)i % N_THEMES]->name; }

/* string from sbuf: 0 family, 1 variant, 2 knob name, 3 knob value, 4 knob unit, 5 wave preset, 6 wave osc mode, 7 wave info */
API void scr_str(int which)
{
    if (which == 12 || which == 13) { char *m = which == 12 ? M.msg : M.msg2; strncpy(m, sbuf, sizeof M.msg - 1); m[sizeof M.msg - 1] = 0; return; }
    char *d = which == 0 ? M.fam : which == 1 ? M.var : which == 2 ? M.kname : which == 3 ? M.kval : which == 4 ? M.kunit
            : which == 5 ? M.w_name : which == 6 ? M.w_mode : which == 8 ? M.l_shape : which == 9 ? M.p_group : which == 10 ? M.e_sub : which == 11 ? M.chords : M.w_info;
    size_t n = which <= 1 ? sizeof M.fam : which == 4 ? sizeof M.kunit : which == 8 ? sizeof M.l_shape : which == 9 ? sizeof M.p_group : which == 10 ? sizeof M.e_sub : which == 11 ? sizeof M.chords : which >= 5 ? sizeof M.w_name : sizeof M.kname;
    strncpy(d, sbuf, n - 1); d[n - 1] = 0;
}

enum { S_SCREEN, S_THEME, S_PLAYING, S_BPM, S_FILTER, S_NFILT, S_STEP, S_BAR, S_BARSPER, S_SWEEP,
       S_RES, S_CUT, S_ENV, S_DRV, S_FC, S_SEL, S_POP_KNOB, S_POP_MODEL, S_BOOT,
       S_V_ON, S_V_MODE, S_V_COMP, S_V_NOISE, S_V_WOW, S_V_IN, S_V_GR,
       S_W_OSC, S_W_POS, S_W_LVL, S_W_CUT, S_W_RES, S_W_HELD, S_W_WT,
       S_E_AMT_LAD, S_E_AMT_SVF, S_E_GATE, S_L_PH, S_L_RATE, S_L_DLY, S_F_SVF, S_F_LAD, S_F_RES, S_F_DRV, S_F_PAR,
       S_F_SVFN, S_F_LADN, S_E_LV0, S_E_LV1, S_P_MODE, S_P_OCT, S_P_VOL, S_P_ON,
       S_SA_ATK, S_SA_DEC, S_SA_LVL, S_SA_FENV, S_SA_FDEC, S_FX_BON, S_TRK };

API void scr_set(int k, int v, uint32_t now)
{
    switch (k) {
    case S_SCREEN: M.screen = (v % SCR_FL_N + SCR_FL_N) % SCR_FL_N; break;
    case S_THEME: M.theme = (v % N_THEMES + N_THEMES) % N_THEMES; break;
    case S_PLAYING: M.playing = v; break;
    case S_BPM: M.bpm = v; break;
    case S_FILTER: M.filter = v; break;
    case S_NFILT: M.nfilt = v; break;
    case S_STEP: M.step = v & 15; break;
    case S_BAR: M.bar = v; break;
    case S_BARSPER: M.bars_per = v; break;
    case S_SWEEP: M.sweep = v; break;
    case S_RES: M.res = v; break;
    case S_CUT: M.cut = v; break;
    case S_ENV: M.env = v; break;
    case S_DRV: M.drv = v; break;
    case S_FC: M.fc = v; break;
    case S_SEL: M.sel = v; break;
    case S_POP_KNOB:                                 /* v = position 0..4096; kname/kval/kunit set before */
    case S_POP_MODEL: {
        int kind = k == S_POP_KNOB ? POP_FL_KNOB : POP_FL_MODEL;
        if (kind == POP_FL_KNOB) M.kpos = v;
        if (M.pop == kind) M.pop_last = (int)now;
        else { if (kind == POP_FL_KNOB) disp = -1; M.pop = kind; M.pop_t0 = M.pop_last = (int)now; }
        break;
    }
    case S_BOOT: M.boot_on = 1; M.boot_t0 = now; break;
    case S_V_ON: M.v_on = v; break;
    case S_V_MODE: M.v_mode = v; break;
    case S_V_COMP: M.v_comp = v; break;
    case S_V_NOISE: M.v_noise = v; break;
    case S_V_WOW: M.v_wow = v; break;
    case S_V_IN: M.v_in = v; break;
    case S_V_GR: M.v_gr = v; break;
    case S_W_OSC: M.w_osc = v; break;
    case S_W_POS: M.w_pos = v; break;
    case S_W_LVL: M.w_lvl = v; break;
    case S_W_CUT: M.w_cut = v; break;
    case S_W_RES: M.w_res = v; break;
    case S_W_HELD: M.w_held = v; break;
    case S_W_WT: M.w_wt = v; break;
    case S_E_AMT_LAD: M.e_amt_lad = v; break;
    case S_E_AMT_SVF: M.e_amt_svf = v; break;
    case S_E_GATE: M.e_gate10 = v; break;
    case S_L_PH: M.l_ph = v; break;
    case S_L_RATE: M.l_rate = v; break;
    case S_L_DLY: M.l_dly = v; break;
    case S_F_SVF: M.f_svf_hz = v; break;
    case S_F_LAD: M.f_lad_hz = v; break;
    case S_F_RES: M.f_res = v; break;
    case S_F_DRV: M.f_drv10 = v; break;
    case S_F_PAR: M.f_par = v; break;
    case S_F_SVFN: M.f_svf_note = v; break;
    case S_F_LADN: M.f_lad_note = v; break;
    case S_E_LV0: M.e_lv[0] = v; break;
    case S_E_LV1: M.e_lv[1] = v; break;
    case S_P_MODE: M.p_mode = v; break;
    case S_P_OCT: M.p_oct = v; break;
    case S_P_VOL: M.p_vol = v; break;
    case S_P_ON: M.p_on = v; break;
    case S_SA_ATK: M.sa_atk = v; break;
    case S_SA_DEC: M.sa_dec = v; break;
    case S_SA_LVL: M.sa_lvl = v; break;
    case S_SA_FENV: M.sa_fenv = v; break;
    case S_SA_FDEC: M.sa_fdec = v; break;
    case S_FX_BON: M.fx_bon = v; break;
    case S_TRK: M.trk = v; break;
    }
}


API int scr_frame(uint32_t now)
{
    static uint32_t last; static bool started;
    int32_t dt = started ? (int32_t)(now - last) : 0; started = true; last = now;
    if (M.theme != M.theme_drawn) {
        M.theme_drawn = M.theme; T = THEMES[M.theme];
        memset(glow, 0, sizeof glow);
    }
    if (T->fps && M.drawn_any && (now - M.drawn) * T->fps < 1000) return 0;
    M.drawn_any = 1; M.drawn = now;

    gfx_begin(fb);
    gfx_ghost(T->ghost, T->line);
    uint32_t bt = now - M.boot_t0;
    bool boot = M.boot_on && bt < TERM_MS;
    if (M.boot_on && !boot) M.boot_on = 0;
    if (boot) scr_term(bt);
    else {
        gfx_rect(0, 0, W, H, T->bg);
        switch (M.screen) {
        case SCR_FL_VINYL: scr_vinyl(now); break;
        case SCR_FL_ENV: scr_env(); break;
        case SCR_FL_LFO: scr_tides(); break;
        case SCR_FL_WFLT: scr_wflt(); break;
        case SCR_FL_PLAY: scr_play(now); break;
        case SCR_FL_SHIFT: scr_shift(); break;
        case SCR_FL_MARBLES: scr_marbles(); break;
        case SCR_FL_BEADS: scr_beads(now); break;
        case SCR_FL_MATRIX: scr_matrix(); break;
        case SCR_FL_SAMPLER: scr_sampler(now); break;
        case SCR_FL_FX: scr_fx(); break;
        case SCR_FL_SAMP_AMP: scr_samp_amp(); break;
        case SCR_FL_DRUMS: scr_drums(now); break;
        case SCR_FL_BASS: scr_bass(); break;
        case SCR_FL_MODAL: scr_modal_draw(now); break;
        case SCR_FL_TFX: scr_tfx(); break;
        case SCR_FL_STEPS: scr_steps(); break;
        case SCR_FL_TLFO: scr_tlfo(); break;
        case SCR_FL_PERF: scr_perf(now); break;
        default: scr_wave(now); break;
        }
        status(now);
        overlay(now, dt);
    }
    if (T->glow) afterglow();
    return 1;
}
