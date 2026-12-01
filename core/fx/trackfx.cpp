// trackfx.cpp - see trackfx.h.
#include "trackfx.h"
#include "rings/dsp/fx/reverb.h"
#include <math.h>
#include <string.h>

namespace {
rings::Reverb s_reverb;
uint16_t s_revBuf[32768];
const int kDly = 65536;				// the delay's memory: 1.49 s at 44.1 kHz
float s_dly[2][kDly];
const int kCho = 4096;				// the chorus's memory: 93 ms
float s_cho[2][kCho];

inline float Clamp (float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
inline float ExpMap (float u, float lo, float hi) { return lo * powf (hi / lo, Clamp (u, 0.f, 1.f)); }
}

// ---------------------------------------------------------------- inserts
void Insert::SetType (int t)
{
	static const float kDefault[kTypes][3] = {
		{0.5f, 0.5f, 1.f},	// off
		{0.3f, 0.7f, 1.f},	// drive
		{0.4f, 0.2f, 1.f},	// crusher
		{0.6f, 0.2f, 0.f},	// filter: low pass
		{0.3f, 0.5f, 0.5f},	// chorus
		{0.4f, 0.4f, 1.f},	// compressor
	};
	type = t < 0 || t >= kTypes ? kOff : t;
	for (int i = 0; i < 3; i++) p[i] = kDefault[type][i];
	m_lp[0] = m_lp[1] = m_hold[0] = m_hold[1] = m_ic1[0] = m_ic1[1] = m_ic2[0] = m_ic2[1] = 0.f;
	m_env = 0.f; m_phase = 0.f; m_count = 0; m_pos = 0;
	memset (m_buf, 0, sizeof m_buf);
}

void Insert::Process (float *L, float *R, int n, float sr)
{
	float *x[2] = {L, R};
	switch (type)
	{
	case kDrive:
	{
		// normalized so a signal at 0.35 keeps its level: quieter parts come up, louder ones are squashed
		const float g = 1.f + 29.f * p[0] * p[0], norm = 0.35f / tanhf (0.35f * g);
		const float lpk = 1.f - expf (-6.2831853f * ExpMap (p[1], 800.f, 18000.f) / sr), mix = Clamp (p[2], 0.f, 1.f);
		for (int c = 0; c < 2; c++)
			for (int i = 0; i < n; i++)
			{
				float d = x[c][i], y = tanhf (d * g) * norm;
				m_lp[c] += (y - m_lp[c]) * lpk;
				x[c][i] = d + (m_lp[c] - d) * mix;
			}
		break;
	}
	case kCrush:
	{
		const float levels = powf (2.f, 16.f - 14.f * Clamp (p[0], 0.f, 1.f)) * 0.5f, inv = 1.f / levels;
		const int down = (int) ExpMap (p[1], 1.f, 40.f);
		const float mix = Clamp (p[2], 0.f, 1.f);
		for (int i = 0; i < n; i++)
		{
			if (m_count <= 0)
			{
				m_count = down;
				for (int c = 0; c < 2; c++) m_hold[c] = floorf (x[c][i] * levels + 0.5f) * inv;
			}
			m_count--;
			for (int c = 0; c < 2; c++) x[c][i] += (m_hold[c] - x[c][i]) * mix;
		}
		break;
	}
	case kFilter:		// a TPT state-variable filter; the mode morphs low pass > band pass > high pass
	{
		const float fc = ExpMap (p[0], 20.f, 20000.f), g = tanf (3.14159265f * Clamp (fc / sr, 0.f, 0.49f));
		const float k = 2.f - 1.95f * Clamp (p[1], 0.f, 1.f), a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
		const float m = Clamp (p[2], 0.f, 1.f);
		const float wl = m < 0.5f ? 1.f - 2.f * m : 0.f, wb = m < 0.5f ? 2.f * m : 2.f - 2.f * m, wh = m > 0.5f ? 2.f * m - 1.f : 0.f;
		for (int c = 0; c < 2; c++)
			for (int i = 0; i < n; i++)
			{
				float v0 = x[c][i], v3 = v0 - m_ic2[c];
				float v1 = a1 * m_ic1[c] + a2 * v3, v2 = m_ic2[c] + a2 * m_ic1[c] + a3 * v3;
				m_ic1[c] = 2.f * v1 - m_ic1[c]; m_ic2[c] = 2.f * v2 - m_ic2[c];
				float lp = v2, bp = v1, hp = v0 - k * v1 - v2;
				x[c][i] = wl * lp + wb * bp * (k < 1.f ? k : 1.f) + wh * hp;
			}
		break;
	}
	case kChorus:		// two delays swept in quadrature, one per side
	{
		const float rate = ExpMap (p[0], 0.05f, 5.f) / sr, depth = 2.f + 380.f * Clamp (p[1], 0.f, 1.f), mix = Clamp (p[2], 0.f, 1.f);
		for (int i = 0; i < n; i++)
		{
			m_phase += rate; if (m_phase >= 1.f) m_phase -= 1.f;
			const float s = sinf (6.2831853f * m_phase), co = cosf (6.2831853f * m_phase);
			for (int c = 0; c < 2; c++)
			{
				m_buf[c][m_pos] = x[c][i];
				float d = 440.f + depth * (1.f + (c ? co : s)) * 0.5f, rp = (float) m_pos - d;
				if (rp < 0.f) rp += 2048.f;
				int i0 = (int) rp; float f = rp - (float) i0;
				float w = m_buf[c][i0 & 2047] + (m_buf[c][(i0 + 1) & 2047] - m_buf[c][i0 & 2047]) * f;
				x[c][i] = x[c][i] * (1.f - 0.5f * mix) + w * mix;
			}
			m_pos = (m_pos + 1) & 2047;
		}
		break;
	}
	case kComp:		// feed-forward, peak, stereo-linked, 4:1
	{
		// made up by a third of the reduction a full-scale signal gets
		const float thrDb = -40.f * Clamp (p[0], 0.f, 1.f), makeup = powf (10.f, -thrDb * 0.75f / 3.f / 20.f);
		const float sp = Clamp (p[1], 0.f, 1.f);
		const float att = expf (-1.f / (sr * ExpMap (sp, 0.03f, 0.001f))), rel = expf (-1.f / (sr * ExpMap (sp, 0.8f, 0.05f)));
		const float mix = Clamp (p[2], 0.f, 1.f);
		// the envelope every sample, the gain every 8 (ramped): a log and a power per 8 samples
		for (int o = 0; o < n; o += 8)
		{
			const int m = n - o < 8 ? n - o : 8;
			for (int i = o; i < o + m; i++)
			{
				float a = fmaxf (fabsf (L[i]), fabsf (R[i]));
				m_env = a > m_env ? a + (m_env - a) * att : a + (m_env - a) * rel;
			}
			float over = 20.f * log10f (m_env + 1e-9f) - thrDb;
			float target = (over > 0.f ? powf (10.f, -over * 0.75f / 20.f) : 1.f) * makeup, g0 = m_lp[0] > 0.f ? m_lp[0] : target;
			const float step = (target - g0) / (float) m;
			for (int i = o; i < o + m; i++)
			{
				g0 += step;
				for (int c = 0; c < 2; c++) x[c][i] += (x[c][i] * g0 - x[c][i]) * mix;
			}
			m_lp[0] = target;		// the last gain
		}
		break;
	}
	default: break;
	}
}

// ---------------------------------------------------------------- sends
void SendFx::Init (float sampleRate)
{
	*this = SendFx ();
	m_sr = sampleRate;
	memset (s_revBuf, 0, sizeof s_revBuf);
	memset (s_dly, 0, sizeof s_dly);
	memset (s_cho, 0, sizeof s_cho);
	s_reverb.Init (s_revBuf);
}

void SendFx::Process (float *aL, float *aR, float *bL, float *bR, float *outL, float *outR, int n, float bpm)
{
	// skipped while nothing is sent and their tails have died away
	float inA = 0.f, inB = 0.f;
	for (int i = 0; i < n; i++)
	{
		inA = fmaxf (inA, fmaxf (fabsf (aL[i]), fabsf (aR[i])));
		inB = fmaxf (inB, fmaxf (fabsf (bL[i]), fabsf (bR[i])));
	}
	const int kSleep = (int) (12.f * m_sr / n);		// 12 s of silence
	if (inA > 1e-6f) { m_revOn = true; m_revQuiet = 0; }
	if (inB > 1e-6f) { m_dlyOn = true; m_dlyQuiet = 0; }
	if (m_revOn)
	{
		s_reverb.set_amount (1.f);
		s_reverb.set_input_gain (0.2f);
		s_reverb.set_time (0.5f + 0.48f * Clamp (revSize, 0.f, 1.f));
		s_reverb.set_diffusion (0.625f);
		s_reverb.set_lp (0.3f + 0.6f * Clamp (revTone, 0.f, 1.f));
		s_reverb.Process (aL, aR, (size_t) n);		// in place: wet only (amount 1)
		float pk = 0.f;
		for (int i = 0; i < n; i++)
		{
			outL[i] += aL[i] * revReturn; outR[i] += aR[i] * revReturn;
			pk = fmaxf (pk, fabsf (aL[i]));
		}
		if (inA <= 1e-6f && pk < 1e-5f && ++m_revQuiet > kSleep) m_revOn = false;
	}
	if (m_dlyOn)
	{
		const float target = Clamp (dlyTime, 0.25f, 16.f) * m_sr * 60.f / (bpm > 1.f ? bpm : 120.f) / 4.f;
		const float tgt = Clamp (target, 4.f, (float) (kDly - 4));
		if (m_dlyT <= 0.f) m_dlyT = tgt;
		const float fb = Clamp (dlyFeedback, 0.f, 0.95f);
		const float lpk = 1.f - expf (-6.2831853f * ExpMap (dlyTone, 500.f, 16000.f) / m_sr);
		float pk = 0.f;
		for (int i = 0; i < n; i++)
		{
			m_dlyT += (tgt - m_dlyT) * 0.0005f;		// a new time glides in, like tape
			float rp = (float) m_dlyW - m_dlyT;
			if (rp < 0.f) rp += (float) kDly;
			int i0 = (int) rp; float f = rp - (float) i0;
			float d[2];
			for (int c = 0; c < 2; c++)
			{
				const float *b = s_dly[c];
				d[c] = b[i0 & (kDly - 1)] + (b[(i0 + 1) & (kDly - 1)] - b[i0 & (kDly - 1)]) * f;
				m_dlyLp[c] += (d[c] - m_dlyLp[c]) * lpk;
			}
			if (dlyPing)
			{
				s_dly[0][m_dlyW] = 0.5f * (bL[i] + bR[i]) + fb * m_dlyLp[1];
				s_dly[1][m_dlyW] = fb * m_dlyLp[0];
			}
			else
			{
				s_dly[0][m_dlyW] = bL[i] + fb * m_dlyLp[0];
				s_dly[1][m_dlyW] = bR[i] + fb * m_dlyLp[1];
			}
			m_dlyW = (m_dlyW + 1) & (kDly - 1);
			outL[i] += d[0] * dlyReturn; outR[i] += d[1] * dlyReturn;
			pk = fmaxf (pk, fabsf (d[0]) + fabsf (d[1]));
		}
		if (inB <= 1e-6f && pk < 1e-5f && ++m_dlyQuiet > kSleep) m_dlyOn = false;
	}
}

void SendFx::ProcessChorus (const float *cL, const float *cR, float *outL, float *outR, int n)
{
	float in = 0.f;
	for (int i = 0; i < n; i++) in = fmaxf (in, fmaxf (fabsf (cL[i]), fabsf (cR[i])));
	if (in > 1e-6f) { m_choOn = true; m_choQuiet = 0; }
	if (!m_choOn) return;
	const float rate = ExpMap (choRate, 0.05f, 3.f) / m_sr, depth = (0.5f + 7.5f * Clamp (choDepth, 0.f, 1.f)) * 0.001f * m_sr;
	const float base = 0.012f * m_sr;
	float pk = 0.f;
	for (int i = 0; i < n; i++)
	{
		m_choPh += rate; if (m_choPh >= 1.f) m_choPh -= 1.f;
		s_cho[0][m_choW] = cL[i]; s_cho[1][m_choW] = cR[i];
		float o[2] = {0.f, 0.f};
		for (int c = 0; c < 2; c++)
			for (int v = 0; v < 3; v++)			// three taps a third of a cycle apart, the sides in quadrature
			{
				const float ph = m_choPh + v / 3.f + c * 0.25f;
				const float d = base + depth * 0.5f * (1.f + sinf (6.2831853f * ph));
				float rp = (float) m_choW - d;
				if (rp < 0.f) rp += (float) kCho;
				const int i0 = (int) rp; const float f = rp - (float) i0;
				const float *b = s_cho[c];
				o[c] += (b[i0 & (kCho - 1)] + (b[(i0 + 1) & (kCho - 1)] - b[i0 & (kCho - 1)]) * f) * 0.4f;
			}
		m_choW = (m_choW + 1) & (kCho - 1);
		outL[i] += o[0] * choReturn; outR[i] += o[1] * choReturn;
		pk = fmaxf (pk, fabsf (o[0]));
	}
	if (in <= 1e-6f && pk < 1e-5f && ++m_choQuiet > (int) (m_sr / n)) m_choOn = false;
}
