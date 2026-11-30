// drums.h - the drum track: four synthesized voices from Mutable Instruments Plaits (MIT, unmodified):
// kick (analog / synthetic), snare (analog / synthetic), closed and open hi-hat (two metallic noise models),
// each with its own Euclidean pattern. Mono out.
#pragma once
#include <stdint.h>

class Drums
{
public:
	enum { kKick, kSnare, kClosed, kOpen, kVoices };
	enum { kInstances = 2 };		// drum machines the engine can have (each its own Plaits engines)
	struct Voice
	{
		int model = 0;			// kick / snare: 0 analog, 1 synthetic; hats: 0 square noise, 1 ring mod
		float note = 36.f;		// MIDI: the voice's pitch
		float tone = 0.5f;		// Plaits' TIMBRE
		float decay = 0.5f;		// MORPH
		float extra = 0.5f;		// HARMONICS: attack FM / snappy / noisiness
		float level = 0.8f;
		bool on = true;
		int steps = 16, hits = 4, rot = 0;
	};
	Voice v[kVoices];

	void Init (float sampleRate, int id = 0);	// id: which engines (0 .. kInstances - 1)
	bool Hit (int voice, int step) const;
	void Tick (int step);			// its patterns: triggers the voices whose step it is
	void Trigger (int voice, float accent);
	void Render (float *out, int n);	// adds n <= 32 frames
	unsigned Triggers (int voice) const { return m_trigs[voice]; }
	unsigned AllTriggers (void) const { return m_trigs[0] + m_trigs[1] + m_trigs[2] + m_trigs[3]; }

private:
	float m_sr = 44100.f;
	int m_id = 0;
	bool m_trig[kVoices] = {};
	float m_accent[kVoices] = {};
	unsigned m_trigs[kVoices] = {};
};
