// stepseq.h - a track's step sequencer, as on an Elektron: up to 64 steps, each a trig or not, with its note,
// velocity, length, micro-timing, trig condition, retrigs and up to four parameter locks; the pattern's length and
// speed per track. It only keeps time and decides what plays: the engine plays the trigs on the track's machine
// and applies the locks (engine.cpp).
//   Note: osc440, the bass, the modal voice: semitones of transposition; the sampler: the slice (-1: the one the
//   lane would play); the drums: which voices (bit 0 kick, 1 snare, 2 closed hat, 3 open hat); Beads: a seed.
//   Conditions: 0 always, 1-4 a probability (12, 25, 50, 75 %), 5-14 A:B (plays on loop A of every B: 1:2, 2:2,
//   1:3, 2:3, 3:3, 1:4, 2:4, 3:4, 4:4, and 1:8), 15 FILL, 16 !FILL, 17 PRE, 18 !PRE (the track's last condition
//   was true / false), 19 FIRST (the first loop only).
#pragma once
#include <stdint.h>

struct StepTrig
{
	bool on = false;
	int8_t note = 0;
	float vel = 0.8f;
	float len = 1.f;		// x the machine's gate
	float micro = 0.f;		// -0.45 .. 0.45 of a step
	uint8_t cond = 0;
	uint8_t retrig = 0;		// extra hits after it, 0..7
	uint8_t rate = 1;		// their spacing: 0 a 16th, 1 a 32nd, 2 a 32nd triplet, 3 a 64th
	int16_t lock[4] = {-1, -1, -1, -1};	// the locked parameter (engine.cpp's codes), -1 none
	float lockV[4] = {};
};

// a pattern's content for one track: what StepSeq keeps between patterns
struct StepPattern
{
	bool on = false;
	int len = 16, speed = 1;
	StepTrig s[64];
};

class StepSeq
{
public:
	enum { kSteps = 64, kConds = 20, kQueue = 32 };
	bool on = false;
	int len = 16;			// 1..64
	int speed = 1;			// 0 x2, 1 x1, 2 x1/2, 3 x1/4
	StepTrig s[kSteps];

	void Reset (void);		// everything off, the defaults
	void Save (StepPattern &p) const;
	void Load (const StepPattern &p);	// a pattern change: its steps, the scheduled trigs dropped
	int Bars (void) const;		// how many bars its pattern lasts (its length at its speed), 0 when off
	bool Empty (void) const;
	// a 16th of the song (g: 16ths since the start), dur16: its length in samples. Schedules the trigs due in it.
	void Tick (long g, double dur16);
	// counts the scheduled trigs down by n samples; returns the next due (its step, -1 none, a retrig: its index
	// 1..7 in *retrig); call until -1
	int Due (int n, int *retrig, float *vel);
	int Pos (void) const { return m_pos; }	// the step playing, for the display (-1 none)
	bool Pass (int step);		// its condition, now (call once per trig)
	static bool fill;		// FILL: the song's fill mode
	void Retrigs (int step, double dur16);	// schedules its retrigs after the hit

private:
	struct Ev { double left; int step; int rt; float vel; };
	Ev m_q[kQueue];
	int m_n = 0;
	long m_loop = 0;
	int m_pos = -1;
	bool m_pre = true;
	uint32_t m_rng = 0x2545f491u;
	void Push (double left, int step, int rt, float vel);
	double m_dur = 0.0;		// a step's length now, samples
};
