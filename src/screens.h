// screens.h - Pyoko's display on the Pi: the page's screens (web/screen/fl_ui.c, open-mpk4 gfx.c) fed from the
// engine and the kernel's settings, as the page feeds them. Portable: the host renderer draws the same frames.
#pragma once
#include <stdint.h>

// the screens the Pi shows (fl_ui.c's numbers)
enum TPyokoScreen { ScreenVinyl = 3, ScreenFilter = 7, ScreenSeq = 8, ScreenSampler = 13, ScreenFx = 14 };

struct TUiTrack
{
	int nSeq, nSteps, nHits, nRot;
	int nModel[2];
	float fCut[2], fRes[2];
	bool bParallel;
};

// what the keys set (the engine holds the rest)
struct TUiState
{
	bool bPlaying;
	float fBpm;
	int nSwing;			// 50..70 %
	int nTrack;			// 0 osc440, 1 the sampler
	TUiTrack Track[2];
	int nPreset, nProg, nStyle, nOctave, nGate10, nVolume10;
	float fSmpPitch;
	bool bSmpOn;
	const char *pSmpName;
	bool bBeads, bVinyl, bVinRecon;
	int nVinComp, nVinNoise, nVinWow;
	float fVinIn, fVinOut;
};

namespace pyoko_ui {
void Init (unsigned nNowMs);			// boot log, then the first screen
void Show (int nScreen, unsigned nNowMs);
int Shown (void);
void Next (int nDir, unsigned nNowMs);		// cycles SEQ (the edited track's), FILTER, FX, VINYL
void Settings (const TUiState &S, unsigned nNowMs);	// after a key: strings, footers, the filter graph
void Live (const TUiState &S, unsigned nNowMs);	// every frame: clock, sampler positions, gain reduction
bool Frame (unsigned nNowMs);			// draws when due; true if the frame changed
const uint16_t *Framebuffer (void);		// W x H RGB565, as the panel takes it (big-endian bytes)
int Width (void);
int Height (void);

// the link to the ESP32-S3 (esp32/pyoko_link.h, link_tx.h)
void LinkFrame (void);				// the current frame's changed rows become packets (only when !LinkBusy)
bool LinkBusy (void);
void LinkNext (uint8_t *pPacket);		// the next one, PYOKO_LINK_PACKET bytes
void LinkResync (void);				// the next frame goes whole
}
