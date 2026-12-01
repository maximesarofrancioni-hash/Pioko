// trackfx.h - the track effects, as on a Tonverk: two insert slots per track, two send effects (a reverb, a
// tempo-synced delay) the tracks send to post-fader.
//   Insert types: 0 off, 1 drive, 2 bit crusher, 3 filter, 4 chorus, 5 compressor; three controls each, 0..1:
//     drive       amount, tone (its low pass), mix (a signal at 0.35 keeps its level)
//     crusher     bits (16 .. 2), downsampling (1x .. 40x), mix
//     filter      cutoff (20 Hz .. 20 kHz), resonance, mode (low pass .. band pass .. high pass)
//     chorus      rate (0.05 .. 5 Hz), depth, mix
//     compressor  amount (threshold 0 .. -40 dB at 4:1, made up by a third of a full-scale signal's reduction),
//                 speed (slow .. fast), mix (parallel)
//   Send A, the reverb: Mutable Instruments Rings' (MIT, unmodified: Griesinger / Dattorro, 4 diffusers and a loop
//   of two all-pass and delay stages): size, tone, return. Send B, the delay: stereo, ping-pong or not, its time in
//   16ths of the song's tempo (up to 1.5 s), feedback, tone (a low pass in the loop), return. Send C, the chorus: an
//   ensemble of three swept delays a side (rate, depth, return).
#pragma once
#include <stdint.h>

class Insert
{
public:
	enum Type { kOff, kDrive, kCrush, kFilter, kChorus, kComp, kTypes };
	int type = kOff;
	float p[3] = {0.5f, 0.5f, 1.f};

	void SetType (int t);				// the type's defaults, its state cleared
	void Process (float *L, float *R, int n, float sr);	// in place

private:
	float m_lp[2] = {}, m_hold[2] = {}, m_ic1[2] = {}, m_ic2[2] = {}, m_env = 0.f, m_phase = 0.f;
	int m_count = 0, m_pos = 0;
	float m_buf[2][2048] = {};			// the chorus's delays
};

class SendFx
{
public:
	// the reverb
	float revSize = 0.6f, revTone = 0.6f, revReturn = 0.7f;
	// the delay
	float dlyTime = 3.f, dlyFeedback = 0.45f, dlyTone = 0.55f, dlyReturn = 0.6f;	// time: 16ths
	bool dlyPing = true;
	// the chorus (send C): an ensemble, three swept delays a side, wet only
	float choRate = 0.35f, choDepth = 0.5f, choReturn = 0.6f;

	void Init (float sampleRate);
	void ProcessChorus (const float *cL, const float *cR, float *outL, float *outR, int n);	// its return added to out
	// the send buses in (a, b: their stereo sums), their returns added to out
	void Process (float *aL, float *aR, float *bL, float *bR, float *outL, float *outR, int n, float bpm);
	bool Busy (void) const { return m_revOn || m_dlyOn; }

private:
	float m_sr = 44100.f;
	bool m_revOn = false, m_dlyOn = false;
	int m_revQuiet = 0, m_dlyQuiet = 0;		// blocks under -100 dB with nothing sent: then skipped
	float m_dlyT = 0.f, m_dlyLp[2] = {};
	int m_dlyW = 0;
	bool m_choOn = false;
	int m_choQuiet = 0, m_choW = 0;
	float m_choPh = 0.f;
};
