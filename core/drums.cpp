// drums.cpp - see drums.h. Plaits' drum models are written for its 48 kHz; their pitch is set here from the real
// rate (f0 = Hz / rate), their envelopes run ~9% longer at 44.1 kHz.
#include "drums.h"
#include <math.h>
#include "plaits/dsp/drums/analog_bass_drum.h"
#include "plaits/dsp/drums/synthetic_bass_drum.h"
#include "plaits/dsp/drums/analog_snare_drum.h"
#include "plaits/dsp/drums/synthetic_snare_drum.h"
#include "plaits/dsp/drums/hi_hat.h"

namespace {
// each drum machine's Plaits engines (Drums::kInstances of them)
struct Engines
{
	plaits::AnalogBassDrum abd;
	plaits::SyntheticBassDrum sbd;
	plaits::AnalogSnareDrum asd;
	plaits::SyntheticSnareDrum ssd;
	plaits::HiHat<plaits::SquareNoise, plaits::SwingVCA, true, false> hatA[2];   // [closed, open], model 0
	plaits::HiHat<plaits::RingModNoise, plaits::LinearVCA, false, true> hatB[2];  // model 1
	float t1[32], t2[32], buf[32];		// scratch: each machine its own (they can render on different cores)
};
Engines g_eng[Drums::kInstances];
}

void Drums::Init (float sampleRate, int id)
{
	m_sr = sampleRate;
	m_id = id < 0 || id >= kInstances ? 0 : id;
	Engines &e = g_eng[m_id];
	e.abd.Init (); e.sbd.Init (); e.asd.Init (); e.ssd.Init ();
	for (auto &h : e.hatA) h.Init ();
	for (auto &h : e.hatB) h.Init ();
	// a house-ish default: four on the floor, snare on 2 and 4, 16th hats, open hat on the off-beats
	v[kKick] = {0, 33.f, 0.45f, 0.5f, 0.3f, 0.9f, true, 16, 4, 0};
	v[kSnare] = {0, 55.f, 0.5f, 0.45f, 0.6f, 0.6f, true, 16, 2, 4};
	v[kClosed] = {0, 67.f, 0.65f, 0.2f, 0.6f, 0.35f, true, 16, 16, 0};
	v[kOpen] = {0, 67.f, 0.6f, 0.62f, 0.6f, 0.35f, true, 16, 4, 2};
	for (int i = 0; i < kVoices; i++) { m_trig[i] = false; m_trigs[i] = 0; }
}

bool Drums::Hit (int voice, int step) const
{
	const Voice &d = v[voice];
	if (d.steps <= 0 || d.hits <= 0) return false;
	int i = ((step + d.rot) % d.steps + d.steps) % d.steps;
	return (i * d.hits) % d.steps < d.hits;
}

void Drums::Tick (int step)
{
	for (int i = 0; i < kVoices; i++)
		if (v[i].on && Hit (i, step))
			Trigger (i, step % 4 == 0 ? 0.9f : 0.6f);
}

void Drums::Trigger (int voice, float accent)
{
	if (voice < 0 || voice >= kVoices) return;
	m_trig[voice] = true;
	m_accent[voice] = accent;
	m_trigs[voice]++;
}

void Drums::Render (float *out, int n)
{
	if (n > 32) n = 32;
	Engines &e = g_eng[m_id];
	auto f0 = [&] (float note) { float f = 440.f * powf (2.f, (note - 69.f) / 12.f) / m_sr; return f > 0.45f ? 0.45f : f; };
	for (int i = 0; i < kVoices; i++)
	{
		const Voice &d = v[i];
		const bool trig = m_trig[i];
		m_trig[i] = false;
		const float acc = m_accent[i], f = f0 (d.note);
		switch (i)
		{
		case kKick:
			if (d.model == 0)
				e.abd.Render (false, trig, acc, f, d.tone, d.decay, fminf (d.extra * 4.f, 1.f),
					      fmaxf (fminf (d.extra * 4.f - 1.f, 1.f), 0.f), e.buf, (size_t) n);
			else
				e.sbd.Render (false, trig, acc, f, d.tone, d.decay, 0.4f - 0.25f * d.decay * d.decay,
					      fminf (d.extra * 2.f, 1.f), fmaxf (d.extra * 2.f - 1.f, 0.f), e.buf, (size_t) n);
			break;
		case kSnare:
			if (d.model == 0) e.asd.Render (false, trig, acc, f, d.tone, d.decay, d.extra, e.buf, (size_t) n);
			else e.ssd.Render (false, trig, acc, f, d.tone, d.decay, d.extra, e.buf, (size_t) n);
			break;
		default:
			if (d.model == 0)
				e.hatA[i - kClosed].Render (false, trig, acc, f, d.tone, d.decay, d.extra, e.t1, e.t2, e.buf, (size_t) n);
			else
				e.hatB[i - kClosed].Render (false, trig, acc, f, d.tone, d.decay, d.extra, e.t1, e.t2, e.buf, (size_t) n);
			break;
		}
		for (int k = 0; k < n; k++) out[k] += e.buf[k] * d.level;
	}
}
