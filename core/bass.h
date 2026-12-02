// bass.h - the mono bass track: one voice, a saw / square morph with a sub-octave square, glide, an AD(S)
// amplitude envelope; it plays the song's roots (chords.h) on its Euclidean lane, or notes from outside
// (the shift register, Marbles). Its filters are the track's VCF (engine.cpp). Mono out.
#pragma once

class MonoBass
{
public:
	enum Pattern { kRoot, kOctaves, kRootFifth, kArp };
	float wave = 0.f;		// 0 saw .. 1 square
	float sub = 0.4f;		// sub-octave square level
	float glideMs = 0.f;
	float attackMs = 2.f, decayMs = 280.f, sustain = 0.5f, releaseMs = 60.f;
	float gate = 0.8f;		// in 16ths
	float level = 0.7f;
	int octave = 0;			// -2..+2, around the chord's root (an octave under the chords)
	int pattern = kRoot;
	int steps = 16, hits = 5, rot = 0;

	void Init (float sampleRate);
	bool Hit (int step) const;
	void Tick (int step, int bar, double samplesPer16th);	// its lane, on the song's chords
	void Play (int step, int bar, double samplesPer16th, float vel, int transpose, float gateMul);	// one hit of its pattern
	void Note (int note, float vel, double gateSamples);	// from outside
	void Release (void) { if (m_gateLeft > 1e-9) m_gateLeft = 1e-9; }	// the gate ends now (MIDI note off)
	void Render (float *out, int n);			// adds n frames
	unsigned Triggers (void) const { return m_trigs; }
	bool Sounding (void) const { return m_env > 1e-4f || m_gateLeft > 0.0; }
	int CurrentNote (void) const { return m_note; }

private:
	float m_sr = 44100.f;
	double m_phase = 0.0, m_subPhase = 0.0;
	float m_freq = 55.f, m_target = 55.f;
	float m_env = 0.f, m_vel = 1.f;
	int m_stage = 0;		// 0 idle / release, 1 attack, 2 decay / sustain
	double m_gateLeft = 0.0;
	int m_note = -1, m_count = 0;
	unsigned m_trigs = 0;
	float m_lp = 0.f;
};
