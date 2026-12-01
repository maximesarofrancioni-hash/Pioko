// stepseq.cpp - see stepseq.h.
#include "stepseq.h"

bool StepSeq::fill = false;

void StepSeq::Reset (void)
{
	on = false; len = 16; speed = 1;
	for (StepTrig &t : s) t = StepTrig ();
	m_n = 0; m_loop = 0; m_pos = -1; m_pre = true; m_rng = 0x2545f491u; m_dur = 0.0;
}

void StepSeq::Save (StepPattern &p) const
{
	p.on = on; p.len = len; p.speed = speed;
	for (int i = 0; i < kSteps; i++) p.s[i] = s[i];
}

void StepSeq::Load (const StepPattern &p)
{
	on = p.on; len = p.len; speed = p.speed;
	for (int i = 0; i < kSteps; i++) s[i] = p.s[i];
	m_n = 0;
}

int StepSeq::Bars (void) const
{
	if (!on) return 0;
	static const int kNum[4] = {1, 1, 2, 4}, kDen[4] = {2, 1, 1, 1};	// 16ths a step
	const int sixteenths = len * kNum[speed & 3] / kDen[speed & 3];
	return (sixteenths + 15) / 16;
}

bool StepSeq::Empty (void) const
{
	for (const StepTrig &t : s) if (t.on) return false;
	return true;
}

void StepSeq::Push (double left, int step, int rt, float vel)
{
	if (m_n >= kQueue) return;
	m_q[m_n++] = {left, step, rt, vel};
}

void StepSeq::Tick (long g, double dur16)
{
	if (!on) return;
	const int L = len < 1 ? 1 : len > kSteps ? kSteps : len;
	// the track's steps in this 16th: x2 two, x1 one, x1/2 every second 16th, x1/4 every fourth
	static const int kMul[4] = {2, 1, 1, 1}, kDiv[4] = {1, 1, 2, 4};
	const int sp = speed < 0 || speed > 3 ? 1 : speed;
	if (g % kDiv[sp]) return;
	const double dur = dur16 * kDiv[sp] / kMul[sp];
	m_dur = dur;
	for (int k = 0; k < kMul[sp]; k++)
	{
		const long t = g / kDiv[sp] * kMul[sp] + k;		// the track's step count
		const int i = (int) (t % L), nx = (int) ((t + 1) % L);
		const double at = k * dur;
		if (k == 0 || i != m_pos) { m_pos = i; }
		if (i == 0) m_loop = t / L;
		const StepTrig &a = s[i], &b = s[nx];
		if (a.on && a.micro >= 0.f) Push (at + a.micro * dur, i, 0, a.vel);
		if (b.on && b.micro < 0.f) Push (at + dur * (1.0 + b.micro), nx, 0, b.vel);
	}
}

void StepSeq::Retrigs (int step, double dur16)
{
	const StepTrig &a = s[step];
	static const double kRate[4] = {1.0, 0.5, 1.0 / 3.0, 0.25};
	const double r = dur16 * kRate[a.rate & 3];
	for (int k = 1; k <= a.retrig; k++)
		Push (k * r, step, k, a.vel * (1.f - 0.08f * k));
}

int StepSeq::Due (int n, int *retrig, float *vel)
{
	for (int i = 0; i < m_n; i++)
		if (m_q[i].left < (double) n)
		{
			const Ev e = m_q[i];
			m_q[i] = m_q[--m_n];
			*retrig = e.rt; *vel = e.vel;
			return e.step;
		}
	for (int i = 0; i < m_n; i++) m_q[i].left -= n;
	return -1;
}

bool StepSeq::Pass (int step)
{
	const int c = s[step].cond;
	bool ok = true;
	static const int kA[10] = {1, 2, 1, 2, 3, 1, 2, 3, 4, 1}, kB[10] = {2, 2, 3, 3, 3, 4, 4, 4, 4, 8};
	if (c >= 1 && c <= 4)
	{
		static const unsigned kP[4] = {12, 25, 50, 75};
		m_rng = m_rng * 1664525u + 1013904223u;
		ok = (m_rng >> 16) % 100u < kP[c - 1];
	}
	else if (c >= 5 && c <= 14) ok = m_loop % kB[c - 5] == kA[c - 5] - 1;
	else if (c == 15) ok = fill;
	else if (c == 16) ok = !fill;
	else if (c == 17) return m_pre;
	else if (c == 18) return !m_pre;
	else if (c == 19) ok = m_loop == 0;
	if (c) m_pre = ok;
	return ok;
}
