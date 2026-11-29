// chords.h - the song's chord progressions: four bars, one chord per bar, shared by every track that plays notes
// (both osc440 tracks, the mono bass). Chord: up to four notes (MIDI, around A3) and the root under it.
#pragma once

struct Chord { int n[4]; int count; int bass; };

namespace chords {
enum { kAmFCG, kLofi, kHouse, kDub, kAmbient, kTripHop, kAcid, kBoomBap, kCount };
const Chord &Get (int prog, int bar);		// bar's chord (bar & 3)
const char *Name (int prog);			// "LOFI"
const char *ChordName (int prog, int i);	// "FMAJ9"
}

// the progression every track follows (fl_wave_cfg (5, p))
extern int g_progression;
