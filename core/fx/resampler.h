// resampler.h - a stereo streaming resampler between two fixed rates: windowed-sinc (Blackman) interpolation from a
// table, its cutoff at 0.45 of the lower rate, about eight zero crossings each side. Feed it blocks of any size;
// take what it can make. Used to run Beads at its codec's rate (24 / 32 / 48 kHz) inside the engine's 44.1 kHz.
#pragma once
#include <math.h>
#include <string.h>

class Resampler
{
public:
	enum { kHist = 256, kRes = 256, kMaxHalf = 24 };

	void Init (float inRate, float outRate)
	{
		m_step = (double) inRate / outRate;
		const double down = m_step > 1.0 ? m_step : 1.0;
		m_fc = (float) (0.45 / down);				// cycles per input sample
		m_half = (int) ceil (8.0 * down);
		if (m_half > kMaxHalf) m_half = kMaxHalf;
		const int n = m_half * kRes;
		for (int j = 0; j <= n; ++j)
		{
			const double t = (double) j / kRes, x = 2.0 * m_fc * t;
			const double s = x == 0.0 ? 1.0 : sin (M_PI * x) / (M_PI * x);
			const double w = 0.42 + 0.5 * cos (M_PI * t / m_half) + 0.08 * cos (2.0 * M_PI * t / m_half);
			m_tab[j] = (float) (2.0 * m_fc * s * w);
		}
		m_tab[n + 1] = 0.f;
		memset (m_l, 0, sizeof m_l); memset (m_r, 0, sizeof m_r);
		m_n = m_half;						// silence before the start, so the first outputs are made
		m_pos = (double) m_half;				// the next output's time, in input samples from m_l[0]
	}

	// input samples in; returns how many were taken (all, unless the history is full)
	int Push (const float *l, const float *r, int n)
	{
		int k = 0;
		for (; k < n && m_n < kHist; ++k) { m_l[m_n] = l[k]; m_r[m_n] = r[k]; ++m_n; }
		return k;
	}

	// outputs made from what is there, up to max; returns how many
	int Pull (float *l, float *r, int max)
	{
		int k = 0;
		while (k < max && (int) m_pos + m_half < m_n)
		{
			const int i0 = (int) m_pos;
			const double fr = m_pos - i0;
			float sl = 0.f, sr = 0.f;
			for (int j = i0 - m_half + 1; j <= i0 + m_half; ++j)
			{
				const float h = Tap ((float) (fr + (i0 - j)));
				sl += m_l[j] * h; sr += m_r[j] * h;
			}
			l[k] = sl; r[k] = sr; ++k;
			m_pos += m_step;
		}
		// drop the history no output needs any more
		const int keep = (int) m_pos - m_half;
		if (keep > 0)
		{
			memmove (m_l, m_l + keep, (size_t) (m_n - keep) * sizeof (float));
			memmove (m_r, m_r + keep, (size_t) (m_n - keep) * sizeof (float));
			m_n -= keep; m_pos -= keep;
		}
		return k;
	}

	double Step (void) const { return m_step; }

private:
	float Tap (float t) const
	{
		t = t < 0.f ? -t : t;
		const float x = t * kRes;
		const int i = (int) x;
		if (i >= m_half * kRes) return 0.f;
		const float f = x - i;
		return m_tab[i] + (m_tab[i + 1] - m_tab[i]) * f;
	}
	double m_step = 1.0, m_pos = 0.0;
	float m_fc = 0.45f;
	int m_half = 8, m_n = 0;
	float m_l[kHist], m_r[kHist];
	float m_tab[kMaxHalf * kRes + 2];
};
