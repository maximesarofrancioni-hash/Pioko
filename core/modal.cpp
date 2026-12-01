// modal.cpp - see modal.h.
#include "modal.h"
#include "chords.h"
#include "elements/dsp/part.h"
#include <string.h>
#include <math.h>

namespace {
elements::Part s_part;				// one: Elements' Part cannot be copied
uint16_t s_reverb[32768];			// Elements' reverb memory (as on the module)
const int kChunk = 16;				// elements::kMaxBlockSize
const float kRate = 32000.f;			// elements::kSampleRate
const int kSleepChunks = 1000;			// 0.5 s under -100 dB with no gate

inline float Hermite (const float *x, float t)
{
	const float c1 = 0.5f * (x[2] - x[0]);
	const float c2 = x[0] - 2.5f * x[1] + 2.f * x[2] - 0.5f * x[3];
	const float c3 = 0.5f * (x[3] - x[0]) + 1.5f * (x[1] - x[2]);
	return ((c3 * t + c2) * t + c1) * t + x[1];
}
}

void ModalTrack::Init (float sampleRate)
{
	*this = ModalTrack ();
	m_sr = sampleRate;
	m_step = kRate / sampleRate;
	memset (s_reverb, 0, sizeof s_reverb);
	s_part.Init (s_reverb);
}

bool ModalTrack::Hit (int step) const
{
	if (steps <= 0 || hits <= 0) return false;
	int i = ((step + rot) % steps + steps) % steps;
	return (i * hits) % steps < hits;
}

void ModalTrack::Tick (int step, int bar, double sp16)
{
	if (!Hit (step)) return;
	Play (step, bar, sp16, step % 4 == 0 ? 0.9f : 0.7f, 0, 1.f);
}

void ModalTrack::Play (int step, int bar, double sp16, float vel, int transpose, float gateMul)
{
	const Chord &c = chords::Get (g_progression, bar);
	const int n = c.count > 0 ? c.count : 1;
	int k = 0;
	switch (pattern)
	{
	case kRoot: k = 0; break;
	case kUp: k = m_count % n; break;
	case kUpDown:
		if (n > 1)
		{
			k = m_idx;
			m_idx += m_dir;
			if (m_idx >= n - 1 || m_idx <= 0) m_dir = -m_dir;
			if (m_idx < 0) m_idx = 0;
			if (m_idx > n - 1) m_idx = n - 1;
		}
		break;
	case kRandom:
		m_rng = m_rng * 1664525u + 1013904223u;
		k = (int) ((m_rng >> 16) % (unsigned) n);
		break;
	}
	m_count++;
	Note (c.n[k] + 12 * octave + transpose, vel, gate * gateMul * sp16);
}

void ModalTrack::Note (int note, float vel, double gateSamples)
{
	if (note < 12 || note > 108) return;
	if (m_gateLeft > 0.0) m_retrig = true;
	m_note = (float) note; m_noteInt = note;
	m_vel = vel;
	m_gateLeft = gateSamples > 1.0 ? gateSamples : 1.0;
	m_trigs++;
	m_awake = true; m_quiet = 0;
}

float ModalTrack::Exciter (void) const { return m_awake ? s_part.exciter_level () : 0.f; }
float ModalTrack::Resonator (void) const { return m_awake ? s_part.resonator_level () : 0.f; }

void ModalTrack::RenderChunk (void)
{
	elements::Patch *p = s_part.mutable_patch ();
	p->exciter_envelope_shape = contour;
	p->exciter_bow_level = bow; p->exciter_bow_timbre = bowTimbre;
	p->exciter_blow_level = blow; p->exciter_blow_meta = flow; p->exciter_blow_timbre = blowTimbre;
	p->exciter_strike_level = strike; p->exciter_strike_meta = mallet; p->exciter_strike_timbre = strikeTimbre;
	p->resonator_geometry = geometry; p->resonator_brightness = brightness; p->resonator_damping = damping;
	p->resonator_position = position; p->space = space;
	if (model != m_m)
	{
		m_m = model < 0 ? 0 : (model > 2 ? 2 : model);
		s_part.set_resonator_model ((elements::ResonatorModel) m_m);
	}
	elements::PerformanceState ps;
	ps.gate = m_gateLeft > 0.0 && !m_retrig;
	m_retrig = false;
	ps.note = m_note;
	ps.modulation = 0.f;
	ps.strength = m_vel;
	static const float kSilence[kChunk] = {};
	float main[kChunk], aux[kChunk];
	s_part.Process (ps, kSilence, kSilence, main, aux, kChunk);
	float peak = 0.f;
	for (int i = 0; i < kChunk; i++)
	{
		m_chunk[0][i] = aux[i];		// Elements' aux is the left of its stereo pair, main the right
		m_chunk[1][i] = main[i];
		peak = fmaxf (peak, fmaxf (fabsf (aux[i]), fabsf (main[i])));
	}
	if (m_gateLeft > 0.0) { m_gateLeft -= kChunk / m_step; m_quiet = 0; }
	else if (peak < 1e-5f) { if (++m_quiet >= kSleepChunks) m_awake = false; }
	else m_quiet = 0;
	m_chunkPos = 0;
}

void ModalTrack::Render (float *outL, float *outR, int n)
{
	if (!m_awake) return;
	const float g = level;
	for (int i = 0; i < n; i++)
	{
		while (m_frac >= 1.0)
		{
			if (m_chunkPos >= kChunk) RenderChunk ();
			for (int c = 0; c < 2; c++)
			{
				m_hist[c][0] = m_hist[c][1]; m_hist[c][1] = m_hist[c][2]; m_hist[c][2] = m_hist[c][3];
				m_hist[c][3] = m_chunk[c][m_chunkPos];
			}
			m_chunkPos++;
			m_frac -= 1.0;
		}
		const float t = (float) m_frac;
		outL[i] += Hermite (m_hist[0], t) * g;
		outR[i] += Hermite (m_hist[1], t) * g;
		m_frac += m_step;
	}
	if (!m_awake)					// gone to sleep in this block: the next note starts clean
	{
		memset (m_hist, 0, sizeof m_hist);
		m_frac = 0.0; m_chunkPos = kChunk;
	}
}
