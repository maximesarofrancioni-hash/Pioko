// modal.h - track 7, the modal voice: Mutable Instruments Elements (MIT, unmodified: an exciter - bow, blow,
// strike - into a resonator - modes, a string, strings - and its reverb). One voice. Elements runs at its own
// 32 kHz; its stereo out is resampled to the engine's rate (4-point Hermite). It plays the song's chord tones
// (chords.h) on its Euclidean lane, or notes from outside (Marbles, the shift register). While no note is held
// and its tail has died away it is not rendered at all.
#pragma once
#include <stdint.h>

class ModalTrack
{
public:
	enum Model { kModal, kString, kStrings };
	enum Pattern { kRoot, kUp, kUpDown, kRandom };
	// Elements' panel, 0..1
	float contour = 0.5f;				// the exciter's envelope: percussive .. swelling
	float bow = 0.f, bowTimbre = 0.5f;
	float blow = 0.f, flow = 0.5f, blowTimbre = 0.5f;
	float strike = 0.8f, mallet = 0.5f, strikeTimbre = 0.5f;
	float geometry = 0.2f, brightness = 0.5f, damping = 0.25f, position = 0.3f, space = 0.5f;
	int model = kModal;
	// the track
	bool on = false;
	float level = 0.6f;
	int seq = 0;					// 0 its Euclidean lane, 1 Marbles (t2 / X2), 2 shift register
	float gate = 1.f;				// in 16ths
	int octave = 0;					// -2..+2 around the chord's voicing
	int pattern = kUp;
	int steps = 16, hits = 3, rot = 0;

	void Init (float sampleRate);			// everything back to its defaults
	bool Hit (int step) const;
	void Tick (int step, int bar, double samplesPer16th);	// its lane, on the song's chords
	void Play (int step, int bar, double samplesPer16th, float vel, int transpose, float gateMul);	// one hit of its pattern
	void Note (int note, float vel, double gateSamples);	// from outside
	void Render (float *outL, float *outR, int n);	// adds n frames
	unsigned Triggers (void) const { return m_trigs; }
	int CurrentNote (void) const { return m_noteInt; }
	bool Awake (void) const { return m_awake; }	// rendered this block (a note held or its tail)
	bool Gate (void) const { return m_gateLeft > 0.0; }	// a note held (the exciter plays: bowed, blown)
	void Release (void) { m_gateLeft = 0.0; }		// the gate ends now (MIDI note off)
	float Exciter (void) const;			// Elements' meters, 0..1
	float Resonator (void) const;

private:
	void RenderChunk (void);			// Elements' next 16 frames at 32 kHz

	float m_sr = 44100.f;
	double m_step = 32000.0 / 44100.0;		// 32 kHz frames per output frame
	double m_frac = 0.0;
	float m_hist[2][4] = {};			// the last four 32 kHz frames, L and R
	float m_chunk[2][16] = {};
	int m_chunkPos = 16;
	double m_gateLeft = 0.0;			// output frames
	bool m_retrig = false;				// a new note while the gate is high: one chunk low first
	float m_note = 60.f, m_vel = 0.8f;
	int m_noteInt = -1, m_count = 0, m_dir = 1, m_idx = 0;
	uint32_t m_rng = 0x9e3779b9u;
	unsigned m_trigs = 0;
	bool m_awake = false;
	int m_quiet = 0;				// chunks since the gate fell with the output under -100 dB
	int m_m = -1;					// the resonator model Elements was last given
};
