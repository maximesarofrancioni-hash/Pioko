// screens.cpp - see screens.h. The values the page computes in JavaScript for these screens (its scrWaveExtra,
// scrFilter with fresp, scrSampler, scrVinyl, scrFx, panelSync) are computed here the same way.
#include "screens.h"
#include "engine.h"
#include "scenes.h"
#include "link_tx.h"
#include <math.h>
#include <string.h>

extern "C" {
void scr_init (void);
void scr_set (int k, int v, uint32_t now);
void scr_str (int which);
void scr_mtext (int slot);
void scr_foot (int i);
char *scr_buf (void);
int scr_frame (uint32_t now);
uint16_t *scr_fb (void);
int scr_w (void);
int scr_h (void);
int scr_ncol (void);
int scr_gh (void);
uint8_t *scr_resp (int i);
void scr_wlane (int n, int k, int r);
uint8_t *scr_smp_ov (void);
int scr_smp_cols (void);
void scr_smp_state (int len, int start, int end, int slices, int mode, int last, int rec, int prog);
void scr_smp_pos (int a, int b, int c, int d);
int16_t *scr_smp_bounds (int n);
void scr_smp_lane (int n, int k, int r, int on);
void scr_beads_state (int time, int size, int dens, int pitch, int freeze, int in, int out);
void scr_drum (int v, int n, int k, int r, int on, int model);
void scr_drum_hit (int v, uint32_t now);
void scr_perf_state (int mutes, int fill, int fader, int kinds);
void scr_perf_hit (int s, uint32_t now);
void scr_msg (int idx, int count, uint32_t now);
void scr_drum_sel (int v);
void scr_bass_lane (int n, int k, int r, int on);
void scr_bass_step (int step, int note);
void scr_bass_cur (int note);
void scr_modal (int model, int bow, int blow, int strike, int geo, int bright, int damp, int pos, int space);
void scr_modal_lane (int n, int k, int r, int on);
void scr_modal_live (int note, int exc, int res);
void scr_tfx_ins (int k, int type, int a, int b, int c);
void scr_tfx_mix (int level, int pan, int sa, int sb);
uint8_t *scr_step_flags (void);
uint8_t *scr_step_vel (void);
void scr_steps_at (int sel, int pos);
void scr_lfo_push (int a, int b, int on1, int on2);
}

namespace {

// fl_ui.c's scr_set keys (the page's SS)
enum { S_SCREEN = 0, S_PLAYING = 2, S_BPM = 3, S_STEP = 6, S_BAR = 7, S_SEL = 15, S_BOOT = 18,
       S_V_ON = 19, S_V_MODE = 20, S_V_COMP = 21, S_V_NOISE = 22, S_V_WOW = 23, S_V_IN = 24, S_V_GR = 25,
       S_W_HELD = 31, S_E_GATE = 35, S_F_SVF = 39, S_F_LAD = 40, S_F_RES = 41, S_F_DRV = 42, S_F_PAR = 43,
       S_F_SVFN = 44, S_F_LADN = 45, S_P_MODE = 48, S_P_OCT = 49, S_P_VOL = 50, S_P_ON = 51, S_FX_BON = 57, S_TRK = 58 };

int nScreen = ScreenSeq;
int nTrackShown = 0;

void Copy (const char *s)
{
	char *b = scr_buf ();
	size_t n = strlen (s);
	if (n > 95) n = 95;
	memcpy (b, s, n);
	b[n] = 0;
}
void Str (int which, const char *s) { Copy (s); scr_str (which); }
void MText (int slot, const char *s) { Copy (s); scr_mtext (slot); }

// small formatting without printf
char *Int (char *p, int v, bool bSign = false)
{
	if (v < 0) { *p++ = '-'; v = -v; }
	else if (bSign) *p++ = '+';
	char d[12]; int n = 0;
	do { d[n++] = (char) ('0' + v % 10); v /= 10; } while (v);
	while (n) *p++ = d[--n];
	*p = 0;
	return p;
}
char *Cat (char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
void Upper (char *p, const char *s, size_t nMax)
{
	size_t i = 0;
	for (; s[i] && i < nMax; i++) p[i] = (s[i] >= 'a' && s[i] <= 'z') ? (char) (s[i] - 32) : (s[i] == '_' ? ' ' : s[i]);
	p[i] = 0;
}
int Round (float v) { return (int) floorf (v + 0.5f); }

// one footer cell, "LABEL|VALUE"
void Foot (int i, const char *pLabel, const char *pValue)
{
	char b[24] = "";
	if (pLabel) { char *p = Cat (b, pLabel); p = Cat (p, "|"); Cat (p, pValue); }
	Copy (b); scr_foot (i);
}
void FootInt (int i, const char *pLabel, int v, bool bSign = false) { char b[12]; Int (b, v, bSign); Foot (i, pLabel, b); }

// ---- the FILTER graph: the models' transfer functions, as the page draws them
struct Cx { float r, i; };
Cx C (float r, float i) { return {r, i}; }
Cx Mul (Cx a, Cx b) { return {a.r * b.r - a.i * b.i, a.r * b.i + a.i * b.r}; }
Cx Add (Cx a, Cx b) { return {a.r + b.r, a.i + b.i}; }
Cx Div (Cx a, Cx b) { float d = b.r * b.r + b.i * b.i; if (d == 0.f) d = 1e-12f; return {(a.r * b.r + a.i * b.i) / d, (a.i * b.r - a.r * b.i) / d}; }
float Mag (Cx a) { return a.r * a.r + a.i * a.i; }

enum { LP2, LP4B, LP4, HP2, BP2, HP2LP1, PHASER, LP3, LHL, BP4, NOTCH, COMB };
const uint8_t kFType[27] = { LP2, LP4B, LP4, LP4, LP4, LP4, LP4, LP2, LP2, LP2, HP2, LP2, BP2, LP4, LP4, HP2LP1, PHASER,
			     LP2, BP2, LP4B, LP3, LHL, LP4, LP4, BP4, NOTCH, COMB };

Cx Resp (int type, float f, float fc, float res)
{
	const float w = f / fc, Q = 0.5f + res * 12.f, k = 3.9f * res;
	const Cx den = C (1 - w * w, w / Q), one = C (1, 0);
	auto poles = [&] (int n) { Cx p = one; for (int j = 0; j < n; j++) p = Mul (p, C (1, w)); return p; };
	switch (type)
	{
	case LP2: return Div (one, den);
	case HP2: return Div (C (-w * w, 0), den);
	case BP2: return Div (C (0, w / Q), den);
	case NOTCH: return Div (C (1 - w * w, 0), den);
	case LP4B: return Mul (Div (one, den), Div (one, C (1 - w * w, w * 1.4f)));
	case BP4: return Mul (Div (C (0, w / Q), den), Div (C (0, w * 1.4f), C (1 - w * w, w * 1.4f)));
	case LP4: return Mul (Div (one, Add (poles (4), C (k, 0))), C (1 + k * 0.5f, 0));
	case LP3: return Mul (Div (one, Add (poles (3), C (k * 0.6f, 0))), C (1 + k * 0.3f, 0));
	case HP2LP1: return Mul (Div (C (-w * w, 0), den), Div (one, C (1, w)));
	case LHL: return Mul (Div (one, den), Div (C (0, w * 2), C (1, w * 2)));
	case PHASER:
	{
		Cx A = Div (C (1, -w), C (1, w)), q = one;
		for (int j = 0; j < 3; j++) q = Mul (q, A);
		return Div (Add (one, q), Add (C (2, 0), C (-res * q.r, -res * q.i)));
	}
	case COMB:
	{
		float g = res * 0.95f, th = 2.f * 3.14159265f * f / fc;
		return Div (one, C (1 - g * cosf (th), g * sinf (th)));
	}
	}
	return one;
}
float NoteHz (float n) { return 440.f * powf (2.f, (n - 69.f) / 12.f); }

// "Cytomic SVF (Low pass)" -> family "CYTOMIC SVF", as the page's splitName
void Family (char *out, const char *name)
{
	const char *cut = 0;
	for (const char *p = name; *p; p++)
		if (*p == ' ' && (p[1] == '(' || (p[1] == '-' && p[2] == ' '))) { cut = p; break; }
	size_t n = cut ? (size_t) (cut - name) : strlen (name);
	if (n > 34) n = 34;
	char b[40]; memcpy (b, name, n); b[n] = 0;
	Upper (out, b, 34);
}

const char *const kSeqShort[3] = { "EUC", "MRB", "SHF" };

int TrackScreen (int t) { static const int k[10] = { ScreenSeq, ScreenSampler, ScreenDrums, ScreenSampler, ScreenSeq, ScreenBass, ScreenModal, ScreenBeads, ScreenDrums, ScreenBass }; return k[t % 10]; }
bool IsTrackScreen (int n) { return n == ScreenLfo || n == ScreenSteps || n == ScreenSeq || n == ScreenSampler || n == ScreenDrums || n == ScreenBass || n == ScreenModal || n == ScreenBeads || n == ScreenFilter || n == ScreenTFx; }
int Lane (int t) { return t == 4 ? 1 : 0; }			// osc440 tracks 1 and 5
int Smp (int t) { return t == 3 ? 1 : 0; }			// samplers 2 and 4
int VcfTrack (int t) { return t + 1; }				// fl_trk_set's numbering: 2, 3, 4, 6

// a track's two filters, from the engine
struct TVcf { int m[2]; float c[2], r[2], drive; bool par, open[2]; };
TVcf Vcf (int t)
{
	TVcf V;
	if (t == 0 || t == 4)
	{
		fl_wave_sel (Lane (t));
		V.m[0] = (int) fl_wave_get (20); V.m[1] = (int) fl_wave_get (21);
		V.c[0] = fl_wave_get (2); V.c[1] = fl_wave_get (7); V.r[0] = fl_wave_get (3); V.r[1] = fl_wave_get (8);
		V.drive = fl_wave_get (9); V.par = fl_wave_get (12) > 0.5f;
		fl_wave_sel (0);
		V.open[0] = V.c[0] >= 135.f && V.r[0] == 0.f; V.open[1] = false;	// osc440 leaves filter 1 out when open
	}
	else
	{
		const int k = VcfTrack (t);
		V.m[0] = (int) fl_trk_get (k, 10); V.m[1] = (int) fl_trk_get (k, 11);
		V.c[0] = fl_trk_get (k, 12); V.c[1] = fl_trk_get (k, 13); V.r[0] = fl_trk_get (k, 14); V.r[1] = fl_trk_get (k, 15);
		V.par = fl_trk_get (k, 16) > 0.5f; V.drive = fl_trk_get (k, 17);
		const float env = fl_trk_get (k, 18);
		for (int j = 0; j < 2; j++) V.open[j] = V.c[j] >= 135.f && V.r[j] == 0.f && env == 0.f;
	}
	return V;
}
int SeqOf (int t)
{
	if (t == 7) return (int) fl_mod_get (3, 11);		// Beads: its seeds
	if (t == 0 || t == 4)
	{
		fl_wave_sel (Lane (t)); int m = (int) fl_wave_cfg_get (0); fl_wave_sel (0);
		return m == 4 ? 1 : m == 3 ? 2 : 0;
	}
	return (int) fl_trk_get (VcfTrack (t), 2);
}

void FilterScreen (int t, unsigned now)
{
	const TVcf V = Vcf (t);
	scr_set (S_SEL, t, now);
	char b[40];
	Family (b, fl_filter_name (V.m[0])); Str (0, b);
	Family (b, fl_filter_name (V.m[1])); Str (1, b);
	scr_set (S_F_SVF, V.open[0] ? 0 : Round (NoteHz (V.c[0])), now);
	scr_set (S_F_LAD, V.open[1] ? 0 : Round (NoteHz (V.c[1])), now);
	scr_set (S_F_SVFN, Round (V.c[0]), now);
	scr_set (S_F_LADN, Round (V.c[1]), now);
	scr_set (S_F_RES, Round (V.r[1] * 100.f), now);
	scr_set (S_F_DRV, Round (V.drive * 10.f), now);
	scr_set (S_F_PAR, V.par ? 1 : 0, now);
	uint8_t *o = scr_resp (1);
	const int ncol = scr_ncol (), gh = scr_gh ();
	for (int i = 0; i < ncol && i < 64; i++)
	{
		float f = 30.f * powf (16000.f / 30.f, (float) (i * 4) / 145.f);
		Cx h[2];
		for (int j = 0; j < 2; j++)
			h[j] = V.open[j] ? C (1, 0) : Resp (kFType[V.m[j] % 27], f, NoteHz (V.c[j]), V.r[j]);
		Cx hh = V.par ? C ((h[0].r + h[1].r) / 2, (h[0].i + h[1].i) / 2) : Mul (h[0], h[1]);
		float db = 10.f * log10f (Mag (hh) + 1e-12f);
		int px = Round ((db + 36.f) / 48.f * (float) gh);
		o[i] = (uint8_t) (px < 0 ? 0 : px > gh ? gh : px);
	}
	FootInt (0, "CT1", Round (V.c[0])); FootInt (1, "RS1", Round (V.r[0] * 100.f));
	FootInt (2, "CT2", Round (V.c[1])); FootInt (3, "RS2", Round (V.r[1] * 100.f));
	FootInt (4, "MD1", V.m[0] + 1); FootInt (5, "MD2", V.m[1] + 1);
	Foot (6, "RTE", V.par ? "PAR" : "SER");
	char d[8]; int dv = Round (V.drive * 10.f); char *p = Int (d, dv / 10); *p++ = '.'; Int (p, dv % 10);
	Foot (7, "DRV", d);
}

void Lane4 (int seq, int hits, int steps, int rot, unsigned now)
{
	Foot (0, "SEQ", kSeqShort[seq % 3]);
	FootInt (4, "HIT", hits); FootInt (5, "STP", steps); FootInt (6, "ROT", rot); FootInt (7, "BPM", Round (fl_get (4)));
	(void) now;
}

void SeqScreen (int t, unsigned now)
{
	const int lane = Lane (t), prog = (int) fl_wave_cfg_get (5);
	fl_wave_sel (lane);
	const int mode = (int) fl_wave_cfg_get (0), oct = (int) fl_wave_cfg_get (1);
	const int gate10 = Round (fl_wave_cfg_get (2) * 10.f), vol10 = Round (fl_wave_cfg_get (3) * 10.f);
	const bool on = fl_wave_cfg_get (4) < 0.5f;
	const int steps = (int) fl_wave_cfg_get (6), hits = (int) fl_wave_cfg_get (7), rot = (int) fl_wave_cfg_get (8);
	fl_wave_sel (0);
	char b[40];
	const int pre = pyoko_lane_preset (lane);
	Upper (b, pre >= 0 ? pyoko_preset_name (pre) : "OSC440", 20); Str (5, b);
	Upper (b, pre >= 0 ? pyoko_preset_group (pre) : "", 14); Str (9, b);
	char ch[40], *p = ch;
	for (int i = 0; i < 4; i++) { if (i) *p++ = '|'; p = Cat (p, fl_chord_name (prog, i)); }
	Str (11, ch);
	scr_set (S_P_MODE, mode, now);
	scr_set (S_P_OCT, oct, now);
	scr_set (S_P_ON, on ? 1 : 0, now);
	scr_set (S_P_VOL, vol10, now);
	scr_set (S_E_GATE, gate10, now);
	scr_wlane (steps, hits, rot);
	static const char *const kSty[5] = { "CHD", "ARP", "BAS", "CHD", "CHD" };
	Lane4 (SeqOf (t), hits, steps, rot, now);
	Foot (1, "STY", kSty[mode % 5]);
	FootInt (2, "OCT", oct, true);
	char g[8]; p = Int (g, gate10 / 10); *p++ = '.'; Int (p, gate10 % 10); Foot (3, "GAT", g);
}

void SamplerScreen (int t, const TUiState &S, unsigned now)
{
	const int which = Smp (t);
	fl_smp_sel (which);
	const float *si = fl_smp_info ();
	int len = (int) si[7], nb = (int) si[10];
	const float pitch = fl_smp_get (2);
	const bool on = fl_smp_get (10) > 0.5f, vari = fl_smp_get (15) < 0.5f;
	const int steps = (int) fl_smp_get (11), hits = (int) fl_smp_get (12), rot = (int) fl_smp_get (13);
	fl_smp_sel (0);
	char sub[48], *p = sub;
	if (len > 0)
	{
		int cs = len / 441;			// centiseconds at 44.1 kHz
		p = Int (p, cs / 100); *p++ = '.'; *p++ = (char) ('0' + cs / 10 % 10); *p++ = (char) ('0' + cs % 10); p = Cat (p, "S  ");
	}
	else p = Cat (p, "-  ");
	p = Cat (p, "AUTO "); p = Int (p, nb); p = Cat (p, "  ");
	p = Int (p, Round (pitch), true); p = Cat (p, vari ? " VARI" : " KEEP");
	char name[24]; Upper (name, S.pSmpName[which] ? S.pSmpName[which] : "SAMPLE", 20);
	MText (0, name); MText (1, sub);
	scr_smp_lane (steps, hits, rot, on ? 1 : 0);
	Lane4 (SeqOf (t), hits, steps, rot, now);
	FootInt (1, "PIT", Round (pitch), true);
	Foot (2, "ON", on ? "ON" : "MUTE"); FootInt (3, "LVL", Round (fl_smp_get (3) * 100.f));
}

void DrumScreen (const TUiState &S, unsigned now)
{
	static const char *const kVoice[4] = { "KCK", "SNR", "HAT", "OPN" };
	for (int v = 0; v < 4; v++)
		scr_drum (v, (int) fl_drum_get (v, 7), (int) fl_drum_get (v, 8), (int) fl_drum_get (v, 9),
			  fl_drum_get (v, 6) > 0.5f && fl_trk_get (S.nTrack == 8 ? 9 : 3, 0) > 0.5f ? 1 : 0, (int) fl_drum_get (v, 0));
	const int v = S.nDrumVoice & 3;
	scr_drum_sel (v);
	char sub[48], *p = sub;
	p = Cat (p, fl_trk_get (3, 0) > 0.5f ? "" : "OFF  ");
	char sc[24]; Upper (sc, S.pScene ? S.pScene : "", 20); Cat (p, sc);
	MText (0, "DRUMS"); MText (1, sub);
	Foot (0, "SEQ", kSeqShort[SeqOf (2) % 3]); Foot (1, "VOC", kVoice[v]);
	static const char *const kModel[4][2] = { { "ANA", "SYN" }, { "ANA", "SYN" }, { "SQR", "RNG" }, { "SQR", "RNG" } };
	Foot (2, "MDL", kModel[v][(int) fl_drum_get (v, 0) & 1]); FootInt (3, "NOT", Round (fl_drum_get (v, 1)));
	FootInt (4, "HIT", (int) fl_drum_get (v, 8)); FootInt (5, "STP", (int) fl_drum_get (v, 7));
	FootInt (6, "ROT", (int) fl_drum_get (v, 9)); FootInt (7, "DEC", Round (fl_drum_get (v, 3) * 100.f));
	(void) now;
}

void BassScreen (int t, unsigned now)
{
	const int b = t == 9 ? 10 : 6;		// bass A or B
	static const char *const kPat[4] = { "ROOT", "OCTAVES", "ROOT-5TH", "ARP" };
	static const char *const kPatS[4] = { "ROT", "OCT", "5TH", "ARP" };
	const bool on = fl_trk_get (b, 0) > 0.5f;
	const int pat = (int) fl_trk_get (b, 29) & 3, oct = (int) fl_trk_get (b, 28);
	const int steps = (int) fl_trk_get (b, 30), hits = (int) fl_trk_get (b, 31), rot = (int) fl_trk_get (b, 32);
	scr_bass_lane (steps, hits, rot, on ? 1 : 0);
	char sub[48], *p = sub;
	p = Cat (p, on ? "" : "OFF  "); p = Cat (p, kPat[pat]); p = Cat (p, "  OCT "); p = Int (p, oct, true);
	p = Cat (p, fl_trk_get (b, 20) > 0.5f ? "  SQUARE" : "  SAW");
	MText (0, "BASS"); MText (1, sub);
	Lane4 (SeqOf (t), hits, steps, rot, now);
	Foot (1, "PAT", kPatS[pat]); FootInt (2, "OCT", oct, true); FootInt (3, "GLD", Round (fl_trk_get (b, 22)));
}

// track 7, the modal voice (Elements): no VCF, its MODAL screen also stands for FILTER
void ModalScreen (unsigned now)
{
	static const char *const kModel[3] = { "MODAL", "STRING", "STRINGS" };
	static const char *const kPat[4] = { "ROOT", "UP", "UP-DOWN", "RANDOM" }, *const kPatS[4] = { "ROT", "UP", "UPDN", "RND" };
	auto P = [] (int k) { return Round (fl_trk_get (7, k) * 100.f); };
	const bool on = fl_trk_get (7, 0) > 0.5f;
	const int model = (int) fl_trk_get (7, 40) % 3, pat = (int) fl_trk_get (7, 57) & 3, oct = (int) fl_trk_get (7, 56);
	const int steps = (int) fl_trk_get (7, 58), hits = (int) fl_trk_get (7, 59), rot = (int) fl_trk_get (7, 60);
	scr_modal (model, P (42), P (44), P (47), P (50), P (51), P (52), P (53), P (54));
	scr_modal_lane (steps, hits, rot, on ? 1 : 0);
	char sub[48], *p = sub;
	p = Cat (p, on ? "" : "OFF  "); p = Cat (p, kModel[model]); p = Cat (p, "  "); p = Cat (p, kPat[pat]);
	p = Cat (p, "  OCT "); p = Int (p, oct, true);
	MText (0, "MODAL"); MText (1, sub);
	Lane4 (SeqOf (6), hits, steps, rot, now);
	Foot (1, "PAT", kPatS[pat]); FootInt (2, "OCT", oct, true); FootInt (3, "GEO", P (50));
}

// LFO: the track's two LFOs - what they move, their rate; their outputs scroll (Live)
const char *CodeName (int c)
{
	switch (c)
	{
	case -1: return "OFF"; case 2: return "LEVEL"; case 3: return "PAN"; case 4: return "SND A"; case 5: return "SND B";
	case 1002: return "CUT 1"; case 1007: return "CUT 2"; case 1003: return "RES 1"; case 1105: return "WAVE 1";
	case 2012: return "CUTOFF"; case 2014: return "RES"; case 2018: return "FENV";
	case 2050: return "GEOMETRY"; case 2051: return "BRIGHT"; case 2052: return "DAMPING"; case 2053: return "POSITION"; case 2054: return "SPACE";
	case 5001: return "TIME"; case 5002: return "SIZE"; case 5005: return "DENSITY"; case 5007: return "WET";
	}
	return "PARAM";
}
void LfoScreen (const TUiState &S, unsigned now)
{
	static const char *const kSync[10] = { "1/16", "1/8", "3/16", "1/4", "3/8", "1/2", "3/4", "BAR", "2BAR", "4BAR" };
	static const char *const kShape[7] = { "SIN", "TRI", "SAW", "RMP", "SQR", "S&H", "SMO" };
	const int s = S.nSlot;
	char sub[48], *p = sub;
	for (int n = 0; n < 2; n++)
	{
		p = Cat (p, n ? "  2 " : "1 "); p = Cat (p, CodeName ((int) fl_lfo_get (s, n, 0)));
		if (fl_lfo_get (s, n, 0) >= 0.f)
		{
			p = Cat (p, " ");
			if (fl_lfo_get (s, n, 3) > 0.5f) p = Cat (p, kSync[(int) fl_lfo_get (s, n, 2) % 10]);
			else { const int r = Round (fl_lfo_get (s, n, 2) * 10.f); p = Int (p, r / 10, false); p = Cat (p, "."); p = Int (p, r % 10, false); p = Cat (p, "HZ"); }
		}
	}
	MText (0, "LFO"); MText (1, sub);
	for (int n = 0; n < 2; n++)
	{
		Foot (n * 4, n ? "DS2" : "DS1", CodeName ((int) fl_lfo_get (s, n, 0)));
		Foot (n * 4 + 1, n ? "SH2" : "SH1", kShape[(int) fl_lfo_get (s, n, 1) % 7]);
		FootInt (n * 4 + 2, n ? "DP2" : "DP1", Round (fl_lfo_get (s, n, 4) * 100.f), true);
		if (fl_lfo_get (s, n, 3) > 0.5f) Foot (n * 4 + 3, n ? "RT2" : "RT1", kSync[(int) fl_lfo_get (s, n, 2) % 10]);
		else
		{
			char b[12], *q = b;
			const int r = Round (fl_lfo_get (s, n, 2) * 10.f);
			q = Int (q, r / 10, false); q = Cat (q, "."); q = Int (q, r % 10, false);
			Foot (n * 4 + 3, n ? "HZ2" : "HZ1", b);
		}
	}
	(void) now;
}

// STEPS: the page of 16 steps that holds the step the keys edit; the step playing (Live)
void StepsScreen (const TUiState &S, unsigned now)
{
	static const char *const kCond[20] = { "", "12%", "25%", "50%", "75%", "1:2", "2:2", "1:3", "2:3", "3:3", "1:4", "2:4",
					       "3:4", "4:4", "1:8", "FIL", "!FL", "PRE", "!PR", "1ST" };
	static const char *const kSpd[4] = { "X2", "X1", "X1/2", "X1/4" };
	const int s = S.nSlot, len = (int) fl_seq_get (s, 1), sel = S.nStep, o = sel / 16 * 16;
	uint8_t *F = scr_step_flags (), *V = scr_step_vel ();
	for (int k = 0; k < 16; k++)
	{
		const int i = o + k;
		bool lock = false;
		for (int j = 0; j < 4; j++) if (fl_step_get (s, i, 10 + j) >= 0.f) lock = true;
		F[k] = (uint8_t) ((fl_step_get (s, i, 0) > 0.5f ? 1 : 0) | (lock ? 2 : 0) | (fl_step_get (s, i, 5) > 0.5f ? 4 : 0) |
				  (fl_step_get (s, i, 6) > 0.5f ? 8 : 0) | (i >= len ? 16 : 0));
		V[k] = (uint8_t) Round (fl_step_get (s, i, 2) * 100.f);
	}
	const int pos = fl_seq_pos (s);
	scr_steps_at (sel - o, pos >= o && pos < o + 16 ? pos - o : -1);
	char sub[48], *p = sub;
	const char pl[3] = { "ABCD"[(int) fl_pat_get (0) & 3], ' ', 0 };
	p = Cat (p, pl);
	p = Cat (p, fl_seq_get (s, 0) > 0.5f ? "" : "OFF  "); p = Int (p, len, false); p = Cat (p, " STEPS "); p = Cat (p, kSpd[(int) fl_seq_get (s, 2) & 3]);
	p = Cat (p, "  STEP "); p = Int (p, sel + 1, false); p = Cat (p, " "); p = Cat (p, kCond[(int) fl_step_get (s, sel, 5) % 20]);
	MText (0, "STEPS"); MText (1, sub);
	Foot (0, "SEQ", fl_seq_get (s, 0) > 0.5f ? "STEPS" : "LANE"); FootInt (1, "LEN", len); FootInt (2, "STP", sel + 1);
	FootInt (3, "TRG", fl_step_get (s, sel, 0) > 0.5f ? 1 : 0);
	FootInt (4, "NOT", Round (fl_step_get (s, sel, 1)), true); FootInt (5, "VEL", Round (fl_step_get (s, sel, 2) * 100.f));
	FootInt (6, "RTG", Round (fl_step_get (s, sel, 6))); FootInt (7, "MIC", Round (fl_step_get (s, sel, 4) * 100.f), true);
	(void) now;
}

// TRACK FX: the slot's inserts, level, pan, sends; the footer: the control the keys change and its neighbours
void TFxScreen (const TUiState &S, unsigned now)
{
	static const char *const kType[6] = { "OFF", "DRIVE", "CRUSH", "FILTER", "CHORUS", "COMP" };
	static const char *const kMach[7] = { "-", "OSC", "SAMPLER", "DRUMS", "BASS", "MODAL", "BEADS" };
	static const char *const kFocus[22] = { "1A", "1B", "1C", "2A", "2B", "2C", "LVL", "PAN", "REV", "DLY",
						"RSZ", "RTN", "RRT", "DTM", "DFB", "DTN", "DRT", "LR1", "LD1", "CHO", "CRT", "MCP" };
	const int s = S.nSlot, b = S.nFxTarget;
	auto G = [s, b] (int k) { return b ? fl_bus_get (b, k) : fl_slot_get (s, k); };
	auto P = [&G] (int k) { return Round (G (k) * 100.f); };
	const int t1 = (int) G (10) % 6, t2 = (int) G (20) % 6;
	scr_tfx_ins (0, t1, P (11), P (12), P (13));
	scr_tfx_ins (1, t2, P (21), P (22), P (23));
	scr_tfx_mix (P (2), P (3), P (4), P (5));
	char title[16], sub[48], *p = title;
	if (b) { p = Cat (p, "BUS "); p = Int (p, b, false); p = Cat (p, " FX"); }
	else { p = Cat (p, "TRACK "); p = Int (p, s, false); p = Cat (p, " FX"); }
	MText (0, title);
	p = sub;
	if (!b) { p = Cat (p, kMach[(int) fl_slot_get (s, 0) % 7]); p = Cat (p, " > "); }
	p = Cat (p, kType[t1]); p = Cat (p, " > "); p = Cat (p, kType[t2]);
	const int out = b ? 0 : (int) fl_slot_get (s, 6);
	p = Cat (p, out ? (out == 1 ? " > BUS 1" : " > BUS 2") : " > MASTER");
	if (fl_master_get (0) > 0.5f) p = Cat (p, " C");
	MText (1, sub);
	// the focus and the next three, with their values
	for (int i = 0; i < 4; i++)
	{
		const int f = (S.nFxFocus + i) % 22;
		int v;
		if (f < 6) v = P ((f < 3 ? 11 : 21) + f % 3);
		else if (f < 10) v = P (f == 6 ? 2 : f == 7 ? 3 : f - 4);
		else if (f < 13) v = Round (fl_send_get (0, f - 10) * 100.f);
		else if (f < 17) v = f == 13 ? Round (fl_send_get (1, 0) * 10.f) : Round (fl_send_get (1, f - 13) * 100.f);
		else if (f == 17) v = Round (fl_lfo_get (s, 0, 2));
		else if (f == 18) v = Round (fl_lfo_get (s, 0, 4) * 100.f);
		else if (f == 19) v = P (7);
		else if (f == 20) v = Round (fl_send_get (2, 2) * 100.f);
		else v = Round (fl_master_get (1) * 100.f);
		char l[8]; char *q = l; q = Cat (q, i == 0 ? ">" : ""); q = Cat (q, kFocus[f]);
		FootInt (i, l, v, f == 7 || f == 18);
	}
	FootInt (4, "LVL", P (2)); FootInt (5, "PAN", P (3), true); FootInt (6, "REV", P (4)); FootInt (7, "DLY", P (5));
	(void) now;
}

// Beads' screen: its controls; the levels come every frame (Live)
void BeadsState (void)
{
	auto P = [] (int k) { return Round (fl_mod_get (3, k) * 100.f); };
	const float *mi = fl_mod_info ();
	auto lv = [] (float x) { int v = Round ((20.f * log10f (x + 1e-6f) + 48.f) / 48.f * 100.f); return v < 0 ? 0 : v > 100 ? 100 : v; };
	const bool on = fl_get (20) > 0.5f;
	scr_beads_state (P (1), P (2), P (5), Round ((fl_mod_get (3, 4) + 24.f) / 48.f * 100.f), fl_mod_get (3, 9) > 0.5f ? 1 : 0,
			 lv (mi[28]), on ? lv (mi[29]) : 0);
}

// track 8, Beads (also its FILTER)
void BeadsScreen (unsigned now)
{
	static const char *const kSrc[9] = { "MIX", "T1 OSC", "T2 SMP", "T3 DRUMS", "T4 SMP2", "T5 OSC2", "T6 BASS", "T7 MODAL", "EXTERNAL" };
	static const char *const kSeed[4] = { "DENSITY", "NOTES", "16THS", "LANE" }, *const kSeedS[4] = { "DNS", "NOT", "16TH", "LANE" };
	const bool on = fl_get (20) > 0.5f, frz = fl_mod_get (3, 9) > 0.5f;
	const int src = (int) fl_mod_get (3, 12) % 9, seed = (int) fl_mod_get (3, 11) & 3;
	char sub[48], *p = sub;
	p = Cat (p, on ? "" : "OFF  "); p = Cat (p, "IN "); p = Cat (p, kSrc[src]); p = Cat (p, frz ? "  FROZEN  " : "  ");
	p = Cat (p, kSeed[seed]);
	MText (0, "BEADS"); MText (1, sub);
	BeadsState ();
	Lane4 (0, (int) fl_mod_get (3, 15), (int) fl_mod_get (3, 14), (int) fl_mod_get (3, 16), now);
	Foot (0, "SED", kSeedS[seed]); Foot (1, "IN", kSrc[src]); FootInt (2, "WET", Round (fl_mod_get (3, 7) * 100.f));
	FootInt (3, "LVL", Round (fl_mod_get (3, 13) * 100.f));
}

void FxScreens (unsigned now)
{
	const bool beads = fl_get (20) > 0.5f, vin = fl_get (30) > 0.5f, recon = fl_get (36) > 0.5f;
	const int comp = Round (fl_get (31)), noise = Round (fl_get (32)), wow = Round (fl_get (33));
	scr_set (S_FX_BON, beads ? 1 : 0, now);
	scr_set (S_V_ON, vin ? 1 : 0, now);
	scr_set (S_V_MODE, recon ? 1 : 0, now);
	scr_set (S_V_COMP, comp, now);
	scr_set (S_V_NOISE, noise, now);
	scr_set (S_V_WOW, wow, now);
	scr_set (S_V_IN, Round (fl_get (34) * 10.f), now);
	BeadsState ();
	FootInt (0, "CMP", comp); FootInt (1, "NOI", noise); FootInt (2, "WOW", wow);
	FootInt (3, "IN", Round (fl_get (34)), true);
	Foot (4, "BDS", beads ? "ON" : "OFF"); Foot (5, "VNL", vin ? "ON" : "OFF");
	FootInt (6, "OUT", Round (fl_get (35)), true); Foot (7, "CMP", recon ? "REC" : "FW");
}

}	// namespace

namespace pyoko_ui {

void Init (unsigned now)
{
	scr_init ();
	scr_set (S_BOOT, 1, now);
	scr_set (S_SCREEN, nScreen, now);
}

int Shown (void) { return nScreen; }

void Show (int n, unsigned now)
{
	if (n == ScreenTrack) n = TrackScreen (nTrackShown);
	if (n == ScreenFilter && nTrackShown == 6) n = ScreenModal;	// the modal voice has no VCF
	if (n == ScreenFilter && nTrackShown == 7) n = ScreenBeads;	// nor has Beads
	nScreen = n;
	scr_set (S_SCREEN, n, now);
}

void Next (int nDir, unsigned now)
{
	// the track's screen, FILTER, TRACK FX, FX, VINYL
	// (the modal voice and Beads: their screen, FX, VINYL - they have no FILTER)
	const bool modal = nTrackShown == 6 || nTrackShown == 7;
	const int kOrder[6] = { TrackScreen (nTrackShown), modal ? ScreenTFx : ScreenFilter, modal ? ScreenFx : ScreenTFx,
				modal ? ScreenVinyl : ScreenFx, modal ? ScreenPerf : ScreenVinyl, ScreenPerf };
	const int n = modal ? 5 : 6;
	int i = 0;
	for (int k = 0; k < n; k++) if (kOrder[k] == nScreen) i = k;
	Show (kOrder[(i + nDir + n) % n], now);
}

// PERFORM: the mutes, the fader, fill, the pattern, the MIDI clock
void PerfState (void)
{
	int mutes = 0, kinds = 0;
	for (int s = 0; s < 8; s++)
	{
		if (fl_slot_get (s + 1, 8) > 0.5f) mutes |= 1 << s;
		kinds |= ((int) fl_slot_get (s + 1, 0) & 7) << (s * 3);
	}
	scr_perf_state (mutes, fl_seq_get (0, 9) > 0.5f ? 1 : 0, Round (fl_perf_get (-1, 0, 0) * 1000.f), kinds);
}
void PerfScreen (unsigned now)
{
	static const char *const kPat = "ABCD";
	char sub[48], *p = sub;
	p = Cat (p, "PATTERN "); char c[2] = { kPat[(int) fl_pat_get (0) & 3], 0 }; p = Cat (p, c);
	if (fl_pat_get (1) >= 0.f) { char n[4] = { ' ', '>', kPat[(int) fl_pat_get (1) & 3], 0 }; p = Cat (p, n); }
	if (fl_pat_get (2) > 0.5f) p = Cat (p, " CHAIN");
	int muted = 0;
	for (int s = 1; s <= 8; s++) if (fl_slot_get (s, 8) > 0.5f) muted++;
	if (muted) { p = Cat (p, "  "); p = Int (p, muted); p = Cat (p, " MUTED"); }
	MText (0, "PERFORM"); MText (1, sub);
	char f[8], *q = f; q = Int (q, Round (fl_perf_get (-1, 0, 0) * 100.f)); Cat (q, "%");
	Foot (0, "FAD", f);
	Foot (1, "FIL", fl_seq_get (0, 9) > 0.5f ? "ON" : "OFF");
	Foot (2, "MID", fl_midi_get (2) > 0.5f ? "CH" : "TRK");
	if (fl_midi_get (1) > 0.5f) { if (fl_midi_get (9) > 0.5f) FootInt (3, "CLK", Round (fl_midi_get (8))); else Foot (3, "CLK", "WAIT"); }
	else Foot (3, "CLK", "OWN");
	// the second line: how many muted, the pattern, how many controls each scene holds
	int nA = 0, nB = 0;
	for (int i = 0; i < 24; i++) { if (fl_perf_get (0, i, 0) > 0.f) nA++; if (fl_perf_get (1, i, 0) > 0.f) nB++; }
	FootInt (4, "MUT", muted);
	char pt[2] = { kPat[(int) fl_pat_get (0) & 3], 0 }; Foot (5, "PAT", pt);
	FootInt (6, "SCA", nA); FootInt (7, "SCB", nB);
	PerfState ();
	(void) now;
}

void Message (const char *pTitle, const char *pLine, const char *pSub, int nIndex, int nCount, unsigned now)
{
	char b[48];
	Upper (b, pTitle ? pTitle : "", 15); Copy (b); scr_str (2);
	Upper (b, pLine ? pLine : "", 39); Copy (b); scr_str (12);
	Upper (b, pSub ? pSub : "", 39); Copy (b); scr_str (13);
	scr_msg (nIndex, nCount, now);
}

void Settings (const TUiState &S, unsigned now)
{
	// a track screen follows the edited track
	if (nTrackShown != S.nTrack && IsTrackScreen (nScreen) && nScreen != ScreenFilter)
	{
		nTrackShown = S.nTrack;
		Show (ScreenTrack, now);
	}
	nTrackShown = S.nTrack;
	scr_set (S_TRK, IsTrackScreen (nScreen) ? S.nSlot : 0, now);
	scr_set (S_BPM, Round (fl_get (4)), now);
	scr_set (S_PLAYING, S.bPlaying ? 1 : 0, now);
	switch (nScreen)
	{
	case ScreenFilter: FilterScreen (S.nTrack, now); break;
	case ScreenSeq: SeqScreen (S.nTrack, now); break;
	case ScreenSampler: SamplerScreen (S.nTrack, S, now); break;
	case ScreenDrums: DrumScreen (S, now); break;
	case ScreenBass: BassScreen (S.nTrack, now); break;
	case ScreenTFx: TFxScreen (S, now); break;
	case ScreenSteps: StepsScreen (S, now); break;
	case ScreenLfo: LfoScreen (S, now); break;
	case ScreenPerf: PerfScreen (now); break;
	case ScreenModal: ModalScreen (now); break;
	case ScreenBeads: BeadsScreen (now); break;
	default: FxScreens (now); break;
	}
}

void Live (const TUiState &S, unsigned now)
{
	scr_set (S_PLAYING, S.bPlaying ? 1 : 0, now);
	const int step = (fl_step () + 15) % 16;		// the step playing (fl_step is the next one)
	scr_set (S_STEP, step, now);
	scr_set (S_BAR, fl_bar (), now);
	const float *ti = fl_trk_info ();
	if (nScreen == ScreenSeq)
		scr_set (S_W_HELD, Lane (S.nTrack) ? (int) ti[7] : fl_wave_held (), now);
	// the drums' hits light their names; the bass's notes fill its roll, step by step
	// (the second drum machine's and bass's in [17..23])
	static unsigned nDrum[4], nBass, nLastStep = 99;
	const int dO = S.nTrack == 8 ? 17 : 0, bO = S.nTrack == 9 ? 21 : 4;
	for (int v = 0; v < 4; v++)
		if ((unsigned) ti[dO + v] != nDrum[v]) { nDrum[v] = (unsigned) ti[dO + v]; scr_drum_hit (v, now); }
	if ((unsigned) step != nLastStep)
	{
		nLastStep = (unsigned) step;
		bool hit = (unsigned) ti[bO] != nBass;
		nBass = (unsigned) ti[bO];
		scr_bass_step (step, hit ? (int) ti[bO + 1] : -1);
	}
	scr_bass_cur (ti[bO + 2] > 0.5f ? (int) ti[bO + 1] : -1);
	if (nScreen == ScreenBeads || nScreen == ScreenFx) BeadsState ();	// its levels
	if (nScreen == ScreenPerf)		// the tracks lighting as they play; the fader / mutes MIDI may move
	{
		static unsigned nTrig[8];
		for (int s = 0; s < 8; s++)
		{
			const unsigned t = (unsigned) fl_slot_get (s + 1, 9);
			if (t != nTrig[s]) { nTrig[s] = t; scr_perf_hit (s, now); }
		}
		PerfState ();
	}
	if (nScreen == ScreenLfo)		// the LFOs' outputs, scrolling
		scr_lfo_push (Round (fl_lfo_get (S.nSlot, 0, 7) * 100.f), Round (fl_lfo_get (S.nSlot, 1, 7) * 100.f),
			      fl_lfo_get (S.nSlot, 0, 0) >= 0.f ? 1 : 0, fl_lfo_get (S.nSlot, 1, 0) >= 0.f ? 1 : 0);
	if (nScreen == ScreenSteps)		// the step playing
	{
		static int nLastPos = -2;
		const int pos = fl_seq_pos (S.nSlot), o = S.nStep / 16 * 16;
		if (pos != nLastPos) { nLastPos = pos; scr_steps_at (S.nStep - o, pos >= o && pos < o + 16 ? pos - o : -1); }
	}
	if (nScreen == ScreenModal)
	{
		const float exc = ti[15] < 1.f ? ti[15] : 1.f, res = 0.6f * sqrtf (ti[16] > 0.f ? ti[16] : 0.f);
		const int e = Round (exc * 100.f), held = ti[24] > 0.5f ? 4 : 0;	// a held gate: the bow, the breath play
		scr_modal_live (ti[14] > 0.5f ? (int) ti[13] : -1, e > held ? e : held, Round ((res < 1.f ? res : 1.f) * 100.f));
	}
	if (nScreen == ScreenVinyl)
	{
		float g = fl_vin_gain ();
		float db = g > 0.f ? 20.f * log10f (g < 1.f ? g : 1.f) : -24.f;
		if (db < -24.f) db = -24.f;
		scr_set (S_V_GR, Round (db * 10.f), now);
	}
	if (nScreen == ScreenSampler)
	{
		const int which = Smp (S.nTrack);
		fl_smp_sel (which);
		const float *si = fl_smp_info ();
		int len = (int) si[7], nb = (int) si[10];
		const int cols = scr_smp_cols ();
		static int nLastLen = -2, nLastNb = -1, nLastWhich = -1;
		if (len != nLastLen || nb != nLastNb || which != nLastWhich)	// the overview, when the sample changes
		{
			memcpy (scr_smp_ov (), fl_smp_overview (cols), (size_t) cols);
			nLastLen = len; nLastNb = nb; nLastWhich = which;
		}
		scr_smp_state (len, Round (fl_smp_get (0) * 1000.f), Round (fl_smp_get (1) * 1000.f), 16, (int) fl_smp_get (6), (int) si[4],
			       (int) si[5], Round (si[6] * 1000.f));
		auto P = [] (float v) { return v < 0.f ? -1 : Round (v * 1000.f); };
		scr_smp_pos (P (si[0]), P (si[1]), P (si[2]), P (si[3]));
		int16_t *b = scr_smp_bounds (nb);
		for (int i = 0; i <= nb && i <= 16; i++) b[i] = (int16_t) Round (si[11 + i] * 1000.f);
		fl_smp_sel (0);
	}
}

bool Frame (unsigned now) { return scr_frame (now) != 0; }
const uint16_t *Framebuffer (void) { return scr_fb (); }
int Width (void) { return scr_w (); }
int Height (void) { return scr_h (); }

static CLinkTx s_Link;
void LinkFrame (void) { s_Link.Frame (scr_fb ()); }
bool LinkBusy (void) { return s_Link.Busy (); }
void LinkNext (uint8_t *pPacket) { s_Link.Next (pPacket); }
void LinkResync (void) { s_Link.Resync (); }

}	// namespace pyoko_ui
