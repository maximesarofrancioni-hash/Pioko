// chords.cpp - see chords.h. Voicings mostly rootless, the root in `bass` (an octave or two under them).
#include "chords.h"

int g_progression = 0;

namespace {
struct Prog { const char *name; Chord c[4]; const char *names[4]; };
const Prog kProgs[chords::kCount] = {
    // A minor: Am F C G triads, the bass an octave under the root
    {"AM F C G", {{{57, 60, 64}, 3, 45}, {{53, 57, 60}, 3, 41}, {{55, 60, 64}, 3, 43}, {{55, 59, 62}, 3, 43}},
     {"AM", "F", "C", "G"}},
    // lofi: Fmaj9 Em9 Dm9 Cmaj9, rootless four-note voicings over the root (a descending iv-iii-ii-I in C)
    {"LOFI", {{{57, 60, 64, 67}, 4, 41}, {{55, 59, 62, 66}, 4, 40}, {{53, 57, 60, 64}, 4, 38}, {{52, 55, 59, 62}, 4, 36}},
     {"FMAJ9", "EM9", "DM9", "CMAJ9"}},
    // deep house: Am9 Dm9 Fmaj9 Em7
    {"HOUSE", {{{60, 64, 67, 71}, 4, 45}, {{53, 57, 60, 64}, 4, 38}, {{57, 60, 64, 67}, 4, 41}, {{55, 59, 62, 64}, 4, 40}},
     {"AM9", "DM9", "FMAJ9", "EM7"}},
    // dub techno: Cm9, Cm9, Fm9, Cm9 - one stab, moving once
    {"DUB", {{{63, 67, 70, 74}, 4, 36}, {{63, 67, 70, 74}, 4, 36}, {{56, 60, 63, 67}, 4, 41}, {{63, 67, 70, 74}, 4, 36}},
     {"CM9", "CM9", "FM9", "CM9"}},
    // ambient: Cmaj9 Am9 Fmaj9 G6
    {"AMBIENT", {{{52, 55, 59, 62}, 4, 36}, {{48, 52, 55, 59}, 4, 33}, {{57, 60, 64, 67}, 4, 41}, {{59, 62, 64, 67}, 4, 43}},
     {"CMAJ9", "AM9", "FMAJ9", "G6"}},
    // trip hop: Dm9 Bbmaj7 Gm7 A7b9
    {"TRIP HOP", {{{53, 57, 60, 64}, 4, 38}, {{58, 62, 65, 69}, 4, 34}, {{55, 58, 62, 65}, 4, 43}, {{55, 58, 61, 64}, 4, 45}},
     {"DM9", "BBMAJ7", "GM7", "A7B9"}},
    // acid: Am Am G F
    {"ACID", {{{57, 60, 64}, 3, 45}, {{57, 60, 64}, 3, 45}, {{55, 59, 62}, 3, 43}, {{53, 57, 60}, 3, 41}},
     {"AM", "AM", "G", "F"}},
    // boom bap: Ebmaj9 Dm7 Cm9 Bb6
    {"BOOM BAP", {{{58, 62, 65, 67}, 4, 39}, {{53, 57, 60, 62}, 4, 38}, {{55, 58, 62, 63}, 4, 36}, {{53, 55, 58, 62}, 4, 34}},
     {"EBMAJ9", "DM7", "CM9", "BB6"}},
};
int Clamp (int p) { return p < 0 || p >= chords::kCount ? 0 : p; }
}

namespace chords {
const Chord &Get (int prog, int bar) { return kProgs[Clamp (prog)].c[bar & 3]; }
const char *Name (int prog) { return kProgs[Clamp (prog)].name; }
const char *ChordName (int prog, int i) { return kProgs[Clamp (prog)].names[i & 3]; }
}
