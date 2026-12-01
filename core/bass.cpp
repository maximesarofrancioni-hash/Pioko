// bass.cpp - see bass.h. Band-limited with polyBLEP.
#include "bass.h"
#include "chords.h"
#include <math.h>

namespace {
inline float Blep (double t, double dt)
{
	if (t < dt) { double x = t / dt; return (float) (x + x - x * x - 1.0); }
	if (t > 1.0 - dt) { double x = (t - 1.0) / dt; return (float) (x * x + x + x + 1.0); }
	return 0.f;
}
float NoteHz (int n) { return 440.f * powf (2.f, (float) (n - 69) / 12.f); }
}

void MonoBass::Init (float sampleRate)
{
	m_sr = sampleRate;
	m_phase = m_subPhase = 0.0; m_env = 0.f; m_stage = 0; m_gateLeft = 0.0; m_note = -1; m_count = 0; m_trigs = 0;
}

bool MonoBass::Hit (int step) const
{
	if (steps <= 0 || hits <= 0) return false;
	int i = ((step + rot) % steps + steps) % steps;
	return (i * hits) % steps < hits;
}

void MonoBass::Tick (int step, int bar, double sp16)
{
	if (!Hit (step)) return;
	Play (step, bar, sp16, step % 4 == 0 ? 1.f : 0.8f, 0, 1.f);
}

void MonoBass::Play (int step, int bar, double sp16, float vel, int transpose, float gateMul)
{
	const Chord &c = chords::Get (g_progression, bar);
	int root = c.bass - 12 + 12 * octave, n = root;
	switch (pattern)
	{
	case kOctaves: n = root + ((m_count & 1) ? 12 : 0); break;
	case kRootFifth: n = root + ((m_count & 1) ? 7 : 0); break;
	case kArp:
	{
		static const int kOrder[4] = {0, 1, 2, 1};
		int k = kOrder[m_count & 3];
		n = k == 0 ? root : c.n[(k - 1) % c.count] - 24 + 12 * octave;
		break;
	}
	default: break;
	}
	m_count++;
	Note (n + transpose, vel, gate * gateMul * sp16);
}

void MonoBass::Note (int note, float vel, double gateSamples)
{
	if (note < 12 || note > 108) return;
	bool legato = m_gateLeft > 0.0 && glideMs > 0.f;
	m_note = note;
	m_target = NoteHz (note);
	if (!legato || m_stage == 0) { m_freq = m_target; m_stage = 1; }
	m_vel = vel;
	m_gateLeft = gateSamples;
	m_trigs++;
}

void MonoBass::Render (float *out, int n)
{
	const float att = 1.f / (attackMs * 0.001f * m_sr + 1.f);
	const float dec = expf (-1.f / (decayMs * 0.001f * m_sr + 1.f));
	const float rel = expf (-1.f / (releaseMs * 0.001f * m_sr + 1.f));
	const float glide = glideMs > 0.f ? 1.f - expf (-1.f / (glideMs * 0.001f * m_sr)) : 1.f;
	if (m_stage == 0 && m_env < 1e-5f && m_gateLeft <= 0.0) return;
	for (int i = 0; i < n; i++)
	{
		if (m_gateLeft > 0.0 && (m_gateLeft -= 1.0) <= 0.0) m_stage = 0;
		if (m_stage == 1) { m_env += att; if (m_env >= 1.f) { m_env = 1.f; m_stage = 2; } }
		else if (m_stage == 2) m_env = sustain + (m_env - sustain) * dec;
		else m_env *= rel;
		m_freq += (m_target - m_freq) * glide;
		const double dt = m_freq / m_sr;
		// saw and square, band-limited, morphed
		double t = m_phase;
		float saw = (float) (2.0 * t - 1.0) - Blep (t, dt);
		double t2 = t + 0.5; if (t2 >= 1.0) t2 -= 1.0;
		float sq = (t < 0.5 ? 1.f : -1.f) + Blep (t, dt) - Blep (t2, dt);
		// sub: a square an octave down
		double s = m_subPhase, sdt = dt * 0.5, s2 = s + 0.5; if (s2 >= 1.0) s2 -= 1.0;
		float subSq = (s < 0.5 ? 1.f : -1.f) + Blep (s, sdt) - Blep (s2, sdt);
		m_lp += 0.25f * (subSq - m_lp);		// rounds the sub
		float x = (saw + (sq - saw) * wave) * 0.6f + m_lp * sub;
		out[i] += x * m_env * m_vel * level;
		m_phase += dt; if (m_phase >= 1.0) m_phase -= 1.0;
		m_subPhase += sdt; if (m_subPhase >= 1.0) m_subPhase -= 1.0;
	}
}
