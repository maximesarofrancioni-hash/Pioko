// wave_lane.h - an osc440 track: osc440's 3rd Wave-style voice engine (TripleWaveGroup x 2 groups = 16 voices,
// unmodified osc440 sources) played on the song's chords (chords.h) by its Euclidean lane, or by the shift
// register / Marbles. Two instances (slots 0 and 1): tracks 1 and 5.
#pragma once
#include <cstdint>

class WaveLane
{
  public:
    enum Mode { kChord = 0, kArp = 1, kBass = 2, kShift = 3, kMarbles = 4 };   // 3, 4: notes come from outside

    void Init(int slot = 0);
    // Restores every parameter to osc440's default, then applies (id, value) pairs.
    void LoadPreset(const float *pairs, int count);
    void SetParam(uint16_t id, float v);
    float Param(uint16_t id) const;
    static int ParamCount();              // osc440's parameters: ids 0 .. ParamCount () - 1

    // Called on every 16th step (0..15) of bar `bar`; samplesPer16th sets the gate length.
    void Tick(int step, int bar, double samplesPer16th);
    // One hit of its style (chords / arp / bass) on bar `bar`'s chord, from the step sequencer: velocity, gate in
    // samples, transposed by `transpose` semitones
    void Play(int bar, float vel, double gateSamples, int transpose);
    // Adds n frames (multiple of 16) of the wave lane into L/R.
    void Render(float *L, float *R, int n);
    void AllNotesOff();
    // A note from an outside source (shift register, Marbles), gate in samples
    void ExternalNote(int note, float vel, double gateSamples);
    void ExternalRelease(int note);           // a held note's gate ends now (MIDI note off)
    // Modulation: base + offset, without changing the stored base value
    void ModParam(uint16_t id, float offset);
    bool Hit(int s) const;
    unsigned noteOns = 0;    // counts note-ons (Tides gate, Beads seed)

    // 128 points of the wave at `position` (0..63, fractional) of table 0/1, -1..1
    const float *WavePoints(int table, float position);
    // The loudest sounding voice's live state: [0..2] wave position per osc, [3..5] pulse width,
    // [6] 1 if a voice sounds (else the parameter values), [7] env 1 level, [8] env 2 level, [9] LFO 1 phase, [10] env 3 level
    const float *Live();

    int mode = kChord;
    int octave = 0;          // -2..+2
    float gate = 1.5f;       // in 16ths
    float volume = 1.f;      // linear
    bool mute = false;
    int steps = 16, hits = 4, rotate = 0;
    int lastChord = 0;       // index in the progression, for the display
    int notesHeld = 0;

  private:
    void NoteOn(int note, float vel);
    struct Held { int note; double left; };
    Held m_held[24];
    int m_nHeld = 0;
    int m_arp = 0;
    int m_slot = 0;
};
