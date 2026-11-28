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
}

namespace {

// fl_ui.c's scr_set keys (the page's SS)
enum { S_SCREEN = 0, S_PLAYING = 2, S_BPM = 3, S_STEP = 6, S_BAR = 7, S_SEL = 15, S_BOOT = 18,
       S_V_ON = 19, S_V_MODE = 20, S_V_COMP = 21, S_V_NOISE = 22, S_V_WOW = 23, S_V_IN = 24, S_V_GR = 25,
       S_W_HELD = 31, S_E_GATE = 35, S_F_SVF = 39, S_F_LAD = 40, S_F_RES = 41, S_F_DRV = 42, S_F_PAR = 43,
       S_F_SVFN = 44, S_F_LADN = 45, S_P_MODE = 48, S_P_OCT = 49, S_P_VOL = 50, S_P_ON = 51, S_FX_BON = 57 };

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

const char *const kSeqShort[3] = { "EUC", "MRB", "SHF" };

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

void FilterScreen (const TUiState &S, unsigned now)
{
	const int t = nTrackShown;
	const TUiTrack &T = S.Track[t];
	const float drive = t == 0 ? fl_wave_get (9) : 1.f;
	bool open[2] = { T.fCut[0] >= 135.f && T.fRes[0] == 0.f, false };
	if (t == 1) open[1] = T.fCut[1] >= 135.f && T.fRes[1] == 0.f;
	scr_set (S_SEL, t, now);
	char b[40];
	Family (b, fl_filter_name (T.nModel[0])); Str (0, b);
	Family (b, fl_filter_name (T.nModel[1])); Str (1, b);
	scr_set (S_F_SVF, open[0] ? 0 : Round (NoteHz (T.fCut[0])), now);
	scr_set (S_F_LAD, open[1] ? 0 : Round (NoteHz (T.fCut[1])), now);
	scr_set (S_F_SVFN, Round (T.fCut[0]), now);
	scr_set (S_F_LADN, Round (T.fCut[1]), now);
	scr_set (S_F_RES, Round (T.fRes[1] * 100.f), now);
	scr_set (S_F_DRV, Round (drive * 10.f), now);
	scr_set (S_F_PAR, T.bParallel ? 1 : 0, now);
	uint8_t *o = scr_resp (1);
	const int ncol = scr_ncol (), gh = scr_gh ();
	for (int i = 0; i < ncol && i < 64; i++)
	{
		float f = 30.f * powf (16000.f / 30.f, (float) (i * 4) / 145.f);
		Cx h[2];
		for (int j = 0; j < 2; j++)
			h[j] = open[j] ? C (1, 0) : Resp (kFType[T.nModel[j] % 27], f, NoteHz (T.fCut[j]), T.fRes[j]);
		Cx hh = T.bParallel ? C ((h[0].r + h[1].r) / 2, (h[0].i + h[1].i) / 2) : Mul (h[0], h[1]);
		float db = 10.f * log10f (Mag (hh) + 1e-12f);
		int px = Round ((db + 36.f) / 48.f * (float) gh);
		o[i] = (uint8_t) (px < 0 ? 0 : px > gh ? gh : px);
	}
	// the page's MODEL page: CT1 RS1 CT2 RS2 | MD1 MD2 RTE DRV
	FootInt (0, "CT1", Round (T.fCut[0])); FootInt (1, "RS1", Round (T.fRes[0] * 100.f));
	FootInt (2, "CT2", Round (T.fCut[1])); FootInt (3, "RS2", Round (T.fRes[1] * 100.f));
	FootInt (4, "MD1", T.nModel[0] + 1); FootInt (5, "MD2", T.nModel[1] + 1);
	Foot (6, "RTE", T.bParallel ? "PAR" : "SER");
	char d[8]; int dv = Round (drive * 10.f); char *p = Int (d, dv / 10); *p++ = '.'; Int (p, dv % 10);
	Foot (7, "DRV", d);
}

void SeqScreen (const TUiState &S, unsigned now)
{
	const TUiTrack &T = S.Track[0];
	char b[40];
	Upper (b, pyoko_preset_name (S.nPreset), 20); Str (5, b);
	Upper (b, pyoko_preset_group (S.nPreset), 14); Str (9, b);
	Str (11, S.nProg ? "FMAJ9|EM9|DM9|CMAJ9" : "AM|F|C|G");
	// the lane's style: chords / arp / bass, or the sequencer standing in for it
	int mode = T.nSeq == 1 ? 4 : T.nSeq == 2 ? 3 : S.nStyle;
	scr_set (S_P_MODE, mode, now);
	scr_set (S_P_OCT, S.nOctave, now);
	scr_set (S_P_ON, 1, now);
	scr_set (S_P_VOL, S.nVolume10, now);
	scr_set (S_E_GATE, S.nGate10, now);
	scr_wlane (T.nSteps, T.nHits, T.nRot);
	static const char *const kSty[3] = { "CHD", "ARP", "BAS" };
	Foot (0, "SEQ", kSeqShort[T.nSeq]); Foot (1, "STY", kSty[S.nStyle % 3]);
	FootInt (2, "OCT", S.nOctave, true);
	char g[8]; char *p = Int (g, S.nGate10 / 10); *p++ = '.'; Int (p, S.nGate10 % 10); Foot (3, "GAT", g);
	FootInt (4, "HIT", T.nHits); FootInt (5, "STP", T.nSteps); FootInt (6, "ROT", T.nRot); FootInt (7, "BPM", Round (S.fBpm));
}

void SamplerScreen (const TUiState &S, unsigned now)
{
	const TUiTrack &T = S.Track[1];
	const float *si = fl_smp_info ();
	int len = (int) si[7], nb = (int) si[10];
	char sub[48], *p = sub;
	if (len > 0)
	{
		int cs = len / 441;			// centiseconds at 44.1 kHz
		p = Int (p, cs / 100); *p++ = '.'; *p++ = (char) ('0' + cs / 10 % 10); *p++ = (char) ('0' + cs % 10); p = Cat (p, "S  ");
	}
	else p = Cat (p, "-  ");
	p = Cat (p, "AUTO "); p = Int (p, nb); p = Cat (p, "  ");
	p = Int (p, Round (S.fSmpPitch), true); p = Cat (p, " VARI");
	char name[24]; Upper (name, S.pSmpName ? S.pSmpName : "SAMPLE", 20);
	MText (0, name); MText (1, sub);
	scr_smp_lane (T.nSteps, T.nHits, T.nRot, S.bSmpOn ? 1 : 0);
	Foot (0, "SEQ", kSeqShort[T.nSeq]); FootInt (1, "PIT", Round (S.fSmpPitch), true);
	Foot (2, "ON", S.bSmpOn ? "ON" : "MUTE"); FootInt (3, "SWG", S.nSwing);
	FootInt (4, "HIT", T.nHits); FootInt (5, "STP", T.nSteps); FootInt (6, "ROT", T.nRot); FootInt (7, "BPM", Round (S.fBpm));
}

void FxScreens (const TUiState &S, unsigned now)
{
	scr_set (S_FX_BON, S.bBeads ? 1 : 0, now);
	scr_set (S_V_ON, S.bVinyl ? 1 : 0, now);
	scr_set (S_V_MODE, S.bVinRecon ? 1 : 0, now);
	scr_set (S_V_COMP, S.nVinComp, now);
	scr_set (S_V_NOISE, S.nVinNoise, now);
	scr_set (S_V_WOW, S.nVinWow, now);
	scr_set (S_V_IN, Round (S.fVinIn * 10.f), now);
	// Beads at the lofi scene's settings (the keys only switch it): time .5, size .5, density .5, pitch 0
	scr_beads_state (50, 50, 50, 50, 0, 0, 0);
	FootInt (0, "CMP", S.nVinComp); FootInt (1, "NOI", S.nVinNoise); FootInt (2, "WOW", S.nVinWow);
	FootInt (3, "IN", Round (S.fVinIn), true);
	Foot (4, "BDS", S.bBeads ? "ON" : "OFF"); Foot (5, "VNL", S.bVinyl ? "ON" : "OFF");
	FootInt (6, "OUT", Round (S.fVinOut), true); Foot (7, "CMP", S.bVinRecon ? "REC" : "FW");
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

void Show (int n, unsigned now) { nScreen = n; scr_set (S_SCREEN, n, now); }

void Next (int nDir, unsigned now)
{
	// SEQ (the track's), FILTER, FX, VINYL
	static const int kOrder[4] = { ScreenSeq, ScreenFilter, ScreenFx, ScreenVinyl };
	int i = 0;
	for (int k = 0; k < 4; k++) if (kOrder[k] == (nScreen == ScreenSampler ? ScreenSeq : nScreen)) i = k;
	i = (i + nDir + 4) % 4;
	int n = kOrder[i];
	if (n == ScreenSeq && nTrackShown == 1) n = ScreenSampler;
	Show (n, now);
}

void Settings (const TUiState &S, unsigned now)
{
	nTrackShown = S.nTrack;
	if (nScreen == ScreenSeq && S.nTrack == 1) Show (ScreenSampler, now);
	if (nScreen == ScreenSampler && S.nTrack == 0) Show (ScreenSeq, now);
	scr_set (S_BPM, Round (S.fBpm), now);
	scr_set (S_PLAYING, S.bPlaying ? 1 : 0, now);
	switch (nScreen)
	{
	case ScreenFilter: FilterScreen (S, now); break;
	case ScreenSeq: SeqScreen (S, now); break;
	case ScreenSampler: SamplerScreen (S, now); break;
	default: FxScreens (S, now); break;
	}
}

void Live (const TUiState &S, unsigned now)
{
	scr_set (S_PLAYING, S.bPlaying ? 1 : 0, now);
	scr_set (S_STEP, (fl_step () + 15) % 16, now);	// the step playing (fl_step is the next one)
	scr_set (S_BAR, fl_bar (), now);
	scr_set (S_W_HELD, fl_wave_held (), now);
	if (nScreen == ScreenVinyl)
	{
		float g = fl_vin_gain ();
		float db = g > 0.f ? 20.f * log10f (g < 1.f ? g : 1.f) : -24.f;
		if (db < -24.f) db = -24.f;
		scr_set (S_V_GR, Round (db * 10.f), now);
	}
	if (nScreen == ScreenSampler)
	{
		const float *si = fl_smp_info ();
		int len = (int) si[7], nb = (int) si[10];
		const int cols = scr_smp_cols ();
		static int nLastLen = -2, nLastNb = -1;
		if (len != nLastLen || nb != nLastNb)		// the overview, when the sample changes
		{
			memcpy (scr_smp_ov (), fl_smp_overview (cols), (size_t) cols);
			nLastLen = len; nLastNb = nb;
		}
		scr_smp_state (len, 0, 1000, 16, 1, (int) si[4], (int) si[5], Round (si[6] * 1000.f));
		auto P = [] (float v) { return v < 0.f ? -1 : Round (v * 1000.f); };
		scr_smp_pos (P (si[0]), P (si[1]), P (si[2]), P (si[3]));
		int16_t *b = scr_smp_bounds (nb);
		for (int i = 0; i <= nb && i <= 16; i++) b[i] = (int16_t) Round (si[11 + i] * 1000.f);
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
