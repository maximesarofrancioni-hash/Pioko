// link_tx.h - the Pi's side of the display link (esp32/pyoko_link.h): splits the rows of a frame that changed since
// the last one sent into packets. Portable, so the host test can check it against the ESP32's decoder.
#pragma once
#include <stdint.h>
#include <string.h>
#include "../esp32/pyoko_link.h"

class CLinkTx
{
public:
	// a new frame (W x H RGB565 words, as the canvas holds them); only while !Busy ()
	void Frame (const uint16_t *pFrame)
	{
		bool bFull = m_bFull;
		m_bFull = false;
		m_nPackets = m_nNext = 0;
		for (int y = 0; y < PYOKO_LINK_H; )
		{
			if (!bFull && memcmp (m_Sent[y], pFrame + y * PYOKO_LINK_W, sizeof m_Sent[y]) == 0) { y++; continue; }
			int n = PYOKO_LINK_H - y < PYOKO_LINK_ROWS ? PYOKO_LINK_H - y : PYOKO_LINK_ROWS;
			memcpy (m_Sent[y], pFrame + y * PYOKO_LINK_W, sizeof m_Sent[0] * n);
			m_Start[m_nPackets] = (uint8_t) y;
			m_Rows[m_nPackets] = (uint8_t) n;
			m_nPackets++;
			y += n;
		}
		m_bFullFrame = bFull;
	}
	bool Busy (void) const { return m_nNext < m_nPackets; }
	// the next packet, PYOKO_LINK_PACKET bytes
	void Next (uint8_t *pPacket)
	{
		const int k = m_nNext++, y = m_Start[k], n = m_Rows[k];
		memset (pPacket, 0, PYOKO_LINK_PACKET);
		pPacket[0] = 'P'; pPacket[1] = 'Y'; pPacket[2] = (uint8_t) y; pPacket[3] = (uint8_t) n;
		pPacket[4] = (uint8_t) ((m_nNext == m_nPackets ? PYOKO_LINK_END : 0) | (m_bFullFrame && k == 0 ? PYOKO_LINK_FULL : 0));
		pPacket[5] = m_nSeq++;
		memcpy (pPacket + PYOKO_LINK_HEADER, m_Sent[y], (size_t) n * PYOKO_LINK_W * 2);
		unsigned nSum = 0;
		for (int i = 0; i < n * PYOKO_LINK_W * 2; i++) nSum += pPacket[PYOKO_LINK_HEADER + i];
		pPacket[6] = (uint8_t) nSum; pPacket[7] = (uint8_t) (nSum >> 8);
	}
	// the next frame goes out whole (start, after a timeout, now and then)
	void Resync (void) { m_bFull = true; m_nPackets = m_nNext = 0; }
	int Packets (void) const { return m_nPackets; }

private:
	uint16_t m_Sent[PYOKO_LINK_H][PYOKO_LINK_W];
	uint8_t m_Start[PYOKO_LINK_H], m_Rows[PYOKO_LINK_H];
	int m_nPackets = 0, m_nNext = 0;
	uint8_t m_nSeq = 0;
	bool m_bFull = true, m_bFullFrame = false;
};
