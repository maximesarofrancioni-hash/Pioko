// screens.h - Pyoko's display on the Pi: the page's screens (web/screen/fl_ui.c, open-mpk4 gfx.c) fed from the
// engine, as the page feeds them. The values come from the engine's getters; only what the engine does not hold
// (the track the keys edit, play / pause...) comes in TUiState. Portable: the host test draws the same frames.
#pragma once
#include <stdint.h>

// the screens (fl_ui.c's numbers); ScreenTrack: the edited track's own (SEQ, SAMPLER, DRUMS, BASS, MODAL or BEADS)
enum TPyokoScreen { ScreenTrack = -1, ScreenVinyl = 3, ScreenFilter = 7, ScreenSeq = 8, ScreenSampler = 13,
		    ScreenFx = 14, ScreenDrums = 16, ScreenBass = 17, ScreenModal = 18,
		    ScreenBeads = 11, ScreenTFx = 19, ScreenSteps = 20, ScreenLfo = 21, ScreenPerf = 22 };

struct TUiState
{
	bool bPlaying;
	int nSlot;			// 1..8: the track (slot) the keys edit
	int nTrack;			// 0..9: the machine instance it plays: osc440, sampler, drums, sampler 2, osc440 2, bass,
					// modal, Beads, drums 2, bass 2
	int nFxFocus;			// the track FX control the keys change (kernel.cpp's FxKey)
	int nStep;			// the step the step keys edit
	int nFxTarget;			// what the track FX keys edit: 0 the track, 1 / 2 bus 1 / 2
	int nDrumVoice;			// 0 kick, 1 snare, 2 closed hat, 3 open hat
	const char *pScene;		// the scene loaded last
	const char *pSmpName[2];	// what each sampler holds
};

namespace pyoko_ui {
void Init (unsigned nNowMs);			// boot log, then the first screen
void Show (int nScreen, unsigned nNowMs);	// ScreenTrack: the edited track's
int Shown (void);
void Next (int nDir, unsigned nNowMs);		// cycles the track's screen, FILTER, FX, VINYL
void Settings (const TUiState &S, unsigned nNowMs);	// after a key: strings, footers, the filter graph
void Live (const TUiState &S, unsigned nNowMs);	// every frame: clock, hits, positions, gain reduction
bool Frame (unsigned nNowMs);			// draws when due; true if the frame changed
// a message over the screen for two seconds: a title, a line as big as fits, a line under it, and where it is among
// nCount of its kind (cells; 0: none) - a project slot, a sample on the card, a MIDI device
void Message (const char *pTitle, const char *pLine, const char *pSub, int nIndex, int nCount, unsigned nNowMs);
const uint16_t *Framebuffer (void);		// W x H RGB565, as the panel takes it (big-endian bytes)
int Width (void);
int Height (void);

// the link to the ESP32-S3 (esp32/pyoko_link.h, link_tx.h)
void LinkFrame (void);				// the current frame's changed rows become packets (only when !LinkBusy)
bool LinkBusy (void);
void LinkNext (uint8_t *pPacket);		// the next one, PYOKO_LINK_PACKET bytes
void LinkResync (void);				// the next frame goes whole
}
