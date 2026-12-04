# Pyoko ぴょこ

(Some files keep their old filter-lab names.)

An eight-track groovebox laid out like an Elektron Tonverk: each track picks its machine - an osc440 3rd Wave-style
voice, a slicing sampler, a drum machine (Mutable Instruments Plaits' drum models), a mono bass (these four through
two [sst-filters](https://github.com/surge-synthesizer/sst-filters) models), a modal voice (Mutable Instruments
Elements) or Beads (on the mix, a track or an external input) - then two insert effects, its level and pan, and two
sends (a reverb, a tempo-synced delay). Sequenced by Euclidean patterns, Mutable Instruments Marbles, a shift
register on the song's chords, or each track's own step sequencer with parameter locks, modulated by Tides 2, the master through the SP-303 Vinyl Sim. Eight scenes set it all up in one go. It runs as a bare-metal Pi 4 kernel
([Circle](https://github.com/rsta2/circle)) into a PCM5102 DAC, and in the browser with a display and an effects
page (see [Browser version](#browser-version)). Both run the same engine, `core/`.

```
            SEQ (per track: Euclid | Marbles | shift register | steps), on the song's chords
Track 1-8:  MACHINE -> INSERT 1 -> INSERT 2 -> level, pan -+-> (BUS 1 / 2: 2 inserts, level, pan, sends) -+
                                                           |                                             v
                                                           +---------------------------------------> MIX -> master
                                                           +-> send A: reverb --+                        compressor ->
                                                           +-> send B: delay  --+--> into the mix         limiter ->
                                                           +-> send C: chorus --+                         Vinyl Sim
MACHINE, one per track, from the instances there are:
  OSC      osc440, 16 voices           -> VCF (2 sst filters, per voice) -> AMP (env 2)     2 (A, B)
  SAMPLER  slicing, resampling the mix -> VCF (2 sst filters)            -> AMP (att/dec)   2
  DRUMS    kick, snare, 2 hats         -> VCF (2 sst filters)            -> level           2
  BASS     saw/square + sub            -> VCF (2 sst filters)            -> AMP (ADSR)      2
  MODAL    Elements: bow / blow / strike -> modes / string / strings, its reverb             1
  BEADS    on the mix (in place, before the sends), a track (taken out of the mix and played
           through it) or the external input; grains at its density or seeded by its lane   1
INSERTS: off, drive, bit crusher, filter, chorus, compressor (core/fx/trackfx.h)
```

**Steps** (`core/stepseq.h`), as on an Elektron: each track can play its own step sequencer instead of its
Euclidean lane, Marbles or the register - up to 64 steps, its length (1-64) and speed (x2, x1, x1/2, x1/4) per track.
Each step is a trig or not, with its note (osc440, bass, modal voice: a transposition; the sampler: a slice, or the
lane's; the drums: which voices), velocity, length, micro-timing (up to 45 % of a step early or late), condition
(12-75 %, A:B such as 1:2 or 3:4, FILL, NOT FILL, PRE, NOT PRE, FIRST), retrigs (up to 7, at 1/16 to 1/64) and up
to four parameter locks: any of the machine's main controls, its inserts' and its sends', set on the trig and back
at the next one. Turned on with an empty grid, it takes the track's lane, so it plays on as it was.

**Patterns**: four (A-D), each the eight tracks' steps (on or not, length, speed, every step and its locks). A pattern
picked plays from the next bar, the steps still in time with the song; a chain of up to eight (A A A B...) plays
each for its length in bars (its longest step track's). Copy to makes a variation of the one playing; Clear empties
it. The sounds are the scene's: a pattern changes what plays, not how it sounds.

**Buses and the master**: a track's output is the master or bus 1 / 2; a bus sums its tracks through two inserts of
its own, its level and pan, and sends of its own. Three sends: A the reverb, B the delay, C a chorus (an ensemble of
three swept delays a side). The master: the sends' returns, a compressor (off by default), the limit, the Vinyl Sim.
The samplers resample the tracks mixed so far, before the buses; Beads on the mix hears it all.

**LFOs**: two per track, each on any control a step can lock (the machine's main controls, its inserts' and sends'):
sine, triangle, saw up and down, square, sample & hold, smooth random; synced to the tempo (1/16 to 4 bars) or free
(Hz); depth (either way, a share of the control's range), phase, free-running or restarted on each of the track's
notes. They swing around where the control is set: turn its knob or lock it on a step and that is the new centre;
off, the control is back where it was set. Both on one control add up.

By default track n plays instance n: 1 osc A, 2 sampler A, 3 drums A, 4 sampler B, 5 osc B, 6 bass A, 7 modal,
8 Beads; drums B and bass B start free. A track takes a free instance of the machine you pick (if both of a kind are
in use, it keeps its machine and says which tracks have them); an instance no track holds is not played, and keeps
its settings. The samplers render after the other tracks, so each resamples everything else. Not yet like the
Tonverk: its bus tracks, a third send, multisampled machines and the per-step parameter locks.

**Scenes** (`core/scenes.cpp`, the same on the Pi and the page): Lofi hip hop (78 BPM), Boom bap (90, an analog kit,
the e-piano on jazzy 9ths, mallet chops on the shift register, the kit and bass glued on a bus), Deep house (122, four on the floor, supersaw stabs,
an octave bass, the master compressed), Dub techno (118, one chord stab thrown into Beads' echoes, its filter swept by an LFO), Ambient (64, a pad drifting with Tides,
glass bells and mallets on Marbles, a big Beads cloud), Trip hop (82, the break slowed down, a glass lead on the shift
register), Acid (126, an acid line on the bass's own steps through a resonant diode ladder: accents that open the filter
with parameter locks, slides, a step every other bar, a retrig fill every fourth; a variation, pattern B, chained
A A A B), Modal (100, the modal voice
struck like a marimba on the lofi 9ths, up and down, over a soft pad). Their tracks use the inserts and sends (the dub
chord into a long dark delay, the house and boom bap kits compressed, the acid line driven, the trip hop break half
crushed). Each starts from the engine's
defaults; tracks a scene does not use stay off.

**The tracks.** The drums are four Plaits voices (analog or synthetic kick and snare, two hi-hat models), each on its
own Euclidean pattern; on Marbles T1 plays the kick, T2 the snare, T3 the hats, on the shift register its bits do.
Sampler 2 has its own half of the sample memory; its demo is 16 mallet notes on A minor pentatonic, one per slice.
The bass plays the chords' roots (root, octaves, root-fifth, arp) or notes from the shift register / Marbles. The
Beads (track 8) is Mutable Instruments Beads' granular processor (its wavetable synth, for when nothing is plugged
in, is left out). On the mix it works as the FX it was; on a track that track plays only through it; on the external
input it is a generator of its own: the page takes the browser's line in / microphone (it asks for access when you
pick it); the Pi has no audio input yet (it needs an I2S ADC, such as a PCM1808 on the PCM5102's bus), so there it
is silent. Its grains come at its density, or are seeded by osc440's notes, every 16th, or the hits of its own
Euclidean lane. Its four quality settings work as on the module, whose codec runs at the setting's rate: dirty tape at
24 kHz (8-bit mu-law, wow and flutter, soft clipping), clean tape at 48 kHz (a half-rate buffer, wow and flutter, some
soft clipping), vintage digital at 32 kHz and digital at 48 kHz. Beads runs at that rate here too (`core/fx/resampler.h`:
windowed-sinc in and out of the engine's 44.1 kHz), so each setting has the module's bandwidth (about 11 kHz at 24 kHz,
14 kHz at 32 kHz) and its times and grain sizes are right; the codec is heard as well - its input soft clipping, its
AC-coupled output and its hiss, recorded with the signal and on the output (about -72 dBFS at 24 kHz, -88 at 32,
under -92 at 48, at 100%; Hiss, on Beads' AMP page, goes from off to 400%). The modal voice is Elements, unmodified: an exciter (bow, blow, strike with its mallet samples, the contour shaping them)
into a resonator (64 modes, a string or strings: geometry, brightness, damping, position) and its reverb (space). It
runs at its own 32 kHz, resampled to 44.1 kHz; one voice, on the chords' tones (root, up, up-down, random) or the shift
register / Marbles (T2 / X2). It has no VCF, and is not rendered while silent; sounding, it costs about 120 M
instructions a second in its modal model (65 M as a string), about 5 % of a Pi 4 core. The
chords are the song's: eight progressions (Am F C G, lofi, house, dub, ambient, trip hop, acid, boom bap) that every
note track follows.

## The Pi 4 kernel

It boots into the **Lofi hip hop** scene: 78 BPM, 62% swing, the e-piano on Fmaj9 Em9 Dm9 Cmaj9 through warm low
passes, the demo break on every 16th at -3 st varispeed, the Vinyl Sim's noise and wow. The serial port plays it, the
ACT LED flashes on every bar, and the DSP load (% of one core), clock and SoC temperature are logged every 10 s. It renders on
the Pi 4's four cores: core 1 osc440 A, core 2 osc440 B, core 0 the sequencing, the drums, basses and modal voice, the
samplers, Beads and the mix, core 3 the master (the sends, the limit, the Vinyl Sim) one block (0.7 ms) behind. The
cores share nothing they write and the mix keeps its order, so the sound is the one-core sound sample for sample, one
block later (`MC=1 ./host/render` runs the same split on threads and checks it). It runs
at 44.1 kHz, the SP-303 Vinyl Sim's rate, like the page. It draws the page's screens and sends them to an
ESP32-S3 AMOLED board (see [Display](#display-esp32-s3-amoled)).

The Vinyl Sim is the SP-303's effects DSP program, decoded from its firmware, run on 24-bit integers:
`core/fx/vinyl.cpp`, a C++ port of the page's `web/vinyl_engine.js`. Its kernel is generated from the page's by
`core/fx/gen_vinyl.py`, and its output is bit-identical to the page's.

### Wiring (Pi 4 -> PCM5102)

| Pi 4   | Pin | PCM5102 |
|--------|-----|---------|
| GPIO18 | 12  | BCK     |
| GPIO19 | 35  | LCK     |
| GPIO21 | 40  | DIN     |
| 3V3    | 1   | VIN     |
| GND    | 6   | GND     |

On GY-PCM5102 boards, connect SCK to GND and set the back jumpers:
1L 2L 3H 4L.

Optional buttons to GND: GPIO17 (pin 11) for the next scene, and GPIO27 (pin 13) for play / pause.

UART: USB-serial adapter on GPIO14/15, 115200 baud.

### Keys (serial terminal)

```
space      play / pause                 l / L    previous / next scene
t / T      tempo -/+ 2 BPM              s / S    swing -/+ 2%
1 - 8      edit track 1 - 8             c        the next chord progression
M          the track's machine: the next one with a free instance
Tab        next screen (display)        i        status      ? help

the edited track
m          on / off
q          sequencer: Euclid > Marbles > shift register
z / x      hits -/+     , / .   steps -/+     v / b   rotate -/+   (its Euclidean pattern; the drums': the voice's)
[ / ]      filter 1 model -/+           { / }    filter 2 model -/+
f / F      filter 1 cutoff -/+ 3 st     g / G    filter 2 cutoff -/+ 3 st
e / E      filter 1 resonance -/+       r / R    filter 2 resonance -/+
p          series / parallel

osc440 (tracks 1, 5)                    samplers (tracks 2, 4)
n / N      next / previous preset       k        demo (track 2: the break, 4: the mallets) >
y          chords / arp / bass                   the e-piano multisample (KEYS) > the demo
o / O      octave -/+                   w        resample 2 bars (from the next downbeat)
                                        j / J    pitch -/+ 1 st
                                        y        KEYS: the chord: root / up / up-down / random
                                        o / O    KEYS: octave -/+

drums (track 3)                         bass (track 6)
a          the next voice               y        root / octaves / root-fifth / arp
A          that voice on / off          o / O    octave -/+
y          its model
j / J      its tune -/+ 1 st

modal (track 7; no VCF: those keys play its resonator)
k          exciter: strike > bow > blow > bow + strike
a / A      contour -/+                  j / J    exciter timbres -/+
y          root / up / up-down / random o / O    octave -/+
[ / ]      resonator: modal / string / strings
f / F      geometry -/+                 g / G    brightness -/+
e / E      damping -/+                  r / R    position -/+
{ / }      space (stereo width, reverb) -/+

Beads (track 8)
[ / ]      input: the mix > tracks 1-7 > external
q          seeds: density > osc notes > 16ths > its lane (z / x, , / ., v / b: the lane)
f / F      time -/+                     g / G    size -/+
e / E      density -/+                  r / R    feedback -/+
{ / }      dry / wet -/+                a / A    reverb -/+
j / J      pitch -/+ 1 st               o / O    its level (on a track or the input) -/+
p          freeze                       k        quality: dirty tape > clean tape > vintage > digital
h / H      the codec's hiss -/+ 25% (0 off, 100% the module's, up to 400%; on track 8 only - elsewhere h is the Vinyl Sim's)

steps (the STEPS screen)
#          the track's step sequencer on / off (turned on empty, it takes the lane)
; / :      the step -/+                 '        its trig on / off
_ / +      its transposition (drums: the next set of voices; sampler: its slice)
"          its condition
P          the next pattern (A-D), from the next bar
X / Y      LFO 1: the next control it moves / its shape (its rate and depth: / and < >)
|          the track's output: the master > bus 1 > bus 2
`          the FX keys (I K / < >) on: the track > bus 1 > bus 2
~          the master compressor on / off
$          projects: the next slot (1-8)
!          save the project to that slot (SD:/pyoko/project<n>.pyk)
@          load the project in that slot
% / ^      samples: the next / previous WAV in SD:/samples
&          load it into the track's sampler (tracks with a sampler)
Z          perform: mute the track being edited / back (it keeps time)
9 / 0      perform: the fader an eighth towards scene A / B
*          perform: fill on / off
W          MIDI: follow a USB MIDI device's clock (and Start / Stop / Continue) or keep the own tempo
Q          MIDI notes: any channel plays the track being edited / channel n plays track n

track FX (the TRACK FX screen)
I / K      insert 1 / 2: off > drive > bit crusher > filter > chorus > compressor
/          the next control: inserts' three each, level, pan, sends A / B, reverb size / tone / return,
           delay time / feedback / tone / return
< / >      change it

B          Beads on / off               V        Vinyl Sim on / off
h / H      Vinyl comp -/+ 8             u / U    Vinyl noise -/+ 8
d / D      Vinyl wow -/+ 8              C        Vinyl compressor: firmware / reconstructed
( / )      Vinyl input -/+ 1 dB         - / =    Vinyl output -/+ 1 dB
```

### Display (ESP32-S3 AMOLED)

PERFORM (Tab cycles to it; `Z`, `9` / `0` and `*` show it): the eight tracks as tiles that light as they play (a
muted one struck out), the fader between scenes A and B, FILL, the pattern, and in the footer the fader, fill, how
MIDI notes are routed and its clock, the mutes and how many controls each scene holds. Project slots, the sample
browser, a sample loaded, MIDI devices and settings show as a message over the screen for two seconds: a title, a
name as large as fits, a line under it, and where it is among its kind (the eight slots as cells, the card's samples
as a bar).

A Waveshare **ESP32-S3-Touch-AMOLED-2.41**, V2 board (PCB marked Rev2.0; V1 boards are wired differently), shows the
page's screens at 4x on its 600 x 450 AMOLED. The Pi draws them (the page's `web/screen/fl_ui.c` on open-mpk4's
`gfx.c`, fed by `src/screens.cpp`) on the 150 x 112 canvas, 30 times a second, and sends the rows that changed over
SPI; the board's firmware (`esp32/`) only receives them and scales them up. Protocol: `esp32/pyoko_link.h`.

| ESP32-S3 board (J8) | Pi 4         | Pin |
|---------------------|--------------|-----|
| GPIO1  (SCLK)       | GPIO11 SCLK  | 23  |
| GPIO2  (MOSI)       | GPIO10 MOSI  | 19  |
| GPIO4  (CS)         | GPIO8  CE0   | 24  |
| GPIO5  (HANDSHAKE)  | GPIO25       | 22  |
| GND                 | GND          | 20  |
| 3V3                 | 3V3          | 17  |

The 3V3 wire powers the board from the Pi; leave it off while the board's USB-C is plugged in (flashing it). Before
each packet the Pi waits for HANDSHAKE, which the board raises when it is ready, so the Pi runs the same with no
display, and a display plugged in late catches up within 5 s.

Flash the board once: download `pyoko-display-esp32s3` from the Actions run and
`esptool.py --chip esp32s3 write_flash 0x0 pyoko-display.bin` (USB-C; hold BOOT while plugging it in if it does not
connect). Or build it with ESP-IDF 5.5: `cd esp32 && idf.py set-target esp32s3 build flash`. Settings at the top of
`esp32/main/main.c`: `FLIP_180` if the picture is upside down, `USE_TE` (frames start on the panel's tearing-effect
pulse), `BRIGHTNESS`.

The screen follows the keys: the edited track's own (SEQ for the osc440s, SAMPLER for the samplers, DRUMS, BASS,
MODAL, BEADS),
FILTER for the filter keys, TRACK FX for the track FX keys, VINYL for the Vinyl Sim's, FX for Beads; **Tab** steps
through the track's screen, FILTER, TRACK FX, FX, VINYL. `make -C host screens && ./host/screens DIR`
draws them on a PC (PPM files) and checks the link.

### Build without a compiler (GitHub Actions)

1. Push this folder to a GitHub repo.
2. Go to Actions -> build. It runs on every push, or start it with
   "Run workflow".
3. Download the `filter-lab-sdcard` artifact and copy it to a FAT32 SD card. `pyoko-display-esp32s3` is the
   display's firmware.

### Build locally

```sh
git clone https://github.com/rsta2/circle.git
mkdir libs && cd libs
git clone https://github.com/surge-synthesizer/sst-filters.git
git clone https://github.com/surge-synthesizer/sst-basic-blocks.git
git clone https://github.com/simd-everywhere/simde.git
git clone https://github.com/pichenettes/eurorack.git
git clone https://github.com/pichenettes/stmlib.git eurorack/stmlib
cd ..
cp circle-config/Config.mk circle/
(cd circle && ./makeall && cd boot && make firmware && make armstub64)
make -C src
```

Toolchain: Arm GNU `aarch64-none-elf`.

The engine (`core/`, osc440 in `third_party/pico-osc440`, eurorack) is built hosted, with libstdc++ headers, into
`src/build/`, while the rest of the kernel stays freestanding Circle. Nothing from libstdc++ is linked: only
`libm`, which Circle links by default (`STDLIB_SUPPORT=1`). `circle-config/Config.mk` raises Circle's
`KERNEL_MAX_SIZE` to 32 MB for the engine's data; the build checks the kernel fits it.

### CPU

osc440's voices run their two sst filters four voices to a unit (`SstQuad`, one voice a lane of sst's SSE / NEON
unit): the filters 2-4 times cheaper per voice when the units are full. A new note goes to a silent voice in the
fullest unit (`OSC440_DENSE_VOICES`), a release ends at -60 dB (`OSC440_ENV_SILENT`), the engine builds with -O3;
filter 2 is the Huovilainen 2010 ladder (model 6) in the scenes, a third of the cost of the bass-comp one. Ambient,
the heaviest scene at first, costs half the instructions it did. What each of the 27 filter models costs, and what
the scenes cost: [docs/filter-costs.md](docs/filter-costs.md). The kernel logs its DSP load every 10 s.

### Host preview

```sh
make -C host                          # needs libs/ as above
./host/render out.wav 16 lofi         # 16 s of the lofi scene; a number for another scene (2: Deep house...)
```

This renders the same engine at 44.1 kHz, as the Pi does, to a WAV file on your PC, to check a change before flashing.

### Sampler

`core/sampler.h/.cpp`: one mono sample in RAM (on the Pi `SAMPLER_FRAMES` floats from the heap, 64 MB = 6.3 min at
44.1 kHz by default). Slice mode cuts the START..END region into 4/8/16 slices or at its onsets (auto: energy-rise
detection, up to 16), and each hit plays the slice under its step (or a random one), choking the previous one; one
shot plays the region. Pitch +-24 st + fine cents (Hermite), varispeed or keep time (two 40 ms grains), attack, decay
(0 = hold), reverse, 4 voices. Resample records the mix from the next downbeat for 1/2/4 bars. A synthesised one-bar
break is loaded at boot.

Keys mode makes it a multisample: the slices (equal or at the onsets) are key zones, zone i rooted at a root note plus
i times a spacing (1-12 semitones); with two velocity layers the first half of the slices is the soft layer and the
second the hard one (velocity 0.6 and up). A note plays the zone nearest it, pitched from its root (varispeed), the
voices overlapping, held for a gate (1/32 to 1/2, or to the zone's end) and released over 120 ms. The Euclid lane
and the steps play the song's chord on it (root, up, up-down or random tones, an octave, the steps' notes
transposing), Marbles and the shift register its tones over two octaves; the page's keyboard plays it, lower on a
key harder. The e-piano multisample (8 notes a major third apart from C2, soft and hard: FM tines, the higher notes
decaying faster) shows it; any sample recorded as a chain of notes maps the same way.

Loading samples: the page loads any audio file the browser decodes; the Pi loads WAVs from `SD:/samples`
(`core/wavload.h`: PCM 8 / 16 / 24 / 32-bit and 32 / 64-bit float, plain or extensible, any channel count mixed to
mono, any rate resampled to 44.1 kHz with 4-point Hermite and, from higher rates, an 8-pole low pass at 17.6 kHz
first). It streams from the card in 64 KB pieces straight into the sampler's memory, so a file can be as long as
that memory; a 44.1 kHz file comes in sample for sample. A file it cannot read leaves the sample playing as it was.
The sample's name (the file's) is kept in the project.

### Performing

Track mutes silence a track's output (faded over a block, no click) while its machine and sequencer play on, so it
comes back in time. Fill turns on the steps' FILL conditions (held on the page, toggled on the Pi). The fader goes
between two scenes, as on an Octatrack: each scene holds up to 24 controls (a track and any control a step can lock,
or Cutoff / Resonance on whatever machine the track has) with a value, and the fader sets each control between its
value in scene A and in scene B; a scene that leaves a control out stands for where the control is - its knob, its
step locks, an LFO swinging around the fader's value all keep working, and turning the knob mid-fade moves that end.
By default scene A is empty and scene B pulls every track's filter down and its reverb send up. With the fader at A
and scene A empty, nothing runs. Mutes, the scenes and the fader are kept in projects.

### MIDI in

The engine reads MIDI bytes (`fl_midi_byte`): on the Pi from a USB MIDI keyboard or controller (plugged in any time),
on the page from Web MIDI (Settings: Connect; Chrome and Edge). Notes play the track being edited, or channel n plays
track n, and hold until their note off: osc440 polyphonic, the bass and the modal voice mono with last-note priority
(release the top key of two and it goes back to the one still held, legato), the drums on GM notes (36 kick, 38 / 40
snare, 42 / 44 closed hat, 46 open hat), the sampler in Keys mode on the note or else from C2 up its slices, Beads a
new seed. CCs move the track's controls as a knob does (an LFO on one follows it): 74 cutoff and 71 resonance (the
modal voice: brightness and damping), 7 level, 10 pan, 91 / 92 / 93 sends A / B / C, 1 LFO 1 depth, 120 / 123 all
notes off. Program changes 0-3 pick patterns A-D (from the next bar). MIDI clock can drive the song: a 16th each 6
pulses, the tempo measured over a beat (for the delay, the LFOs, the gates), Start from the top, Stop, Continue, song
position. On the Pi the USB driver queues the bytes and each 32-frame block takes them, so a note lands within
0.7 ms of its arrival.

### Projects

`core/project.h/.cpp`: everything Pyoko holds, in one `.pyk` file: the machines in the slots, their inserts, levels,
pans and sends, the buses, the master compressor, the send effects, the four patterns (every step, its trig
condition, retrigs, micro-timing and locks), the chain, the LFOs, osc440's parameters (its whole patch and mod matrix),
the samplers' (Keys mode too), drums', basses' and the modal voice's controls, Marbles, Tides, the shift register,
Beads, the Vinyl Sim, the tempo and swing, three names (the project's and the two samples'), and both samplers'
audio (16-bit, scaled to its peak). The page saves and opens them (SEQ page: Project, or drop a `.pyk` on the
page); the Pi keeps eight on its SD card (`$ ! @`). The same file goes both ways.

The file is chunks (a tag, a size, the data) after a header: the controls as setter calls (family, index, key,
value), applied in order after a reset, so a loader skips what it does not know and later versions stay readable.
Saving lets the step locks and LFOs go for the moment it reads the controls, so the file has their base values,
then puts the locks back: saving mid-play changes no sample of the audio. A project without samples is about 0.4 MB.
Every scene saved and loaded again renders the same, sample for sample, except for the samples' own 16-bit rounding.

### Logo

`docs/logo/`: ぴょこ System, hand painted - each stroke a centre line with a brush's pressure (a pressed entry, then a
flick, a stop where the ink pools a little, or a hook), its two edges and its path wavering as a hand does, the
bristles showing through where the brush runs dry; the handakuten a small ring painted in one movement. The kana are
carved out of a vermilion seal whose own edge is painted. The vertical seal holds ぴょこ and システム in two columns,
read right to left as on a hanko (`pyoko-system-vertical`); the round seal has ぴょこ over システム, the horizontal one
ぴょこ | システム. Each is stamped (an inked edge and grain, by SVG filters) and flat (clean vector, for print,
silkscreen and the front plate). `explore/` tries other directions after Japanese product graphics of the 70s (brown
rounded kana over warm stripes; a sunburst badge), 80s (slanted sunset-gradient kana cut by stripes on navy; a city-pop
sliced sun over the sea) and 90s (a riso-printed sticker, pink over an offset blue; an LCD dot matrix), with the same
kana paths drawn monoline (`explore.py`, `explore/preview.png`). `make_logo.py` draws them all (`python3 docs/logo/make_logo.py`); `preview.png` and `preview-vertical.png` show them.

## License

sst-filters is GPL-3, so this project is GPL-3 too.

## Browser version on a Pi 4

For quick tests, the full browser version runs on a Pi 4 with Raspberry Pi OS
(with desktop), with no build step and no DAC: sound comes out of the
headphone jack or HDMI.

```sh
git clone https://github.com/maximesarofrancioni-hash/Pioko.git
cd Pioko
./pi/run-browser.sh             # full screen; Alt+F4 quits
./pi/run-browser.sh --window    # in a window
./pi/install-autostart.sh       # optional: start it at every desktop login
```

Press Play on the page. Pick the audio output from the speaker icon in the
taskbar.

## Browser version

The browser version runs the same engine as the Pi, with the display and every control on the page, laid out as the
signal path above (eight tracks into the Vinyl Sim).

The page is laid out as the instrument will be: a front plate and a 16 x 8 RGB grid beside it. The plate's sections,
in signal order, each have a few dedicated encoders acting on the track being edited and a triangle key that shows
that section's page on the display: SEQ (tempo, swing), SOURCE (three controls that follow the track's machine - wave,
wave envelope, tune on osc440; start, end, pitch on the sampler; tune, tone, decay on the drums...; SHIFT + its
triangle: the next machine), FILTER (cutoff, resonance, drive or envelope), AMP (attack, decay), MOD (LFO 1 rate and
depth; the triangle steps through LFO, TIDES and the matrix), FX (reverb and delay sends) and OUT (level, pan; the
triangle: the Vinyl Sim). Under the display four screen encoders reach the rest of the page shown - its line 1, or its
line 2 after the bank key (or a double click). TRANSPORT holds PLAY, SHIFT and the eight tracks; PERFORM the A / B
fader. The grid's keys pick its mode: STEPS (a row per track in its colour, 16 steps, the playheads; tap a step to
put a trig there - a track still on its lane starts from it; SHIFT + a row edits that track), TRACK (the track's 64
steps; the selected step's velocity, note or drum voices, retrigs and condition; the tracks, length and speed),
PERFORM (mutes, patterns A-D, the chain, fill held, the fader as 16 pads, the eight scenes, the tracks) and KEYS
(the track played from the grid, rows a fourth apart, SHIFT an octave up). The top bar loads samples, opens and
saves projects and holds the settings.

The display is 150 x 112, shown at 4x on a 600 x 450 AMOLED. Its footer has two parameter lines: line 1 is what
the four front panel encoders turn on the current page, line 2 the four encoders under the screen (the page maps eight
parameters per page in `PAGES`; the panel under the display mirrors them).

Sources: osc440 is in `third_party/pico-osc440`; built with `OSC440_SST_FILTERS` it uses the sst filters (without
the flag it keeps its own SVF and ladder, so its RP2350 build is unchanged). The Mutable Instruments code comes from
pichenettes/eurorack (MIT), unmodified, via `core/mods/` and `web/tides_view/`. The page runs the Vinyl Sim in JavaScript (`web/vinyl_engine.js`); the
engine's C++ port (`fl_vin_set`) stays off there. `web/build.sh` (needs Emscripten)
needs `LIBS_DIR` (sst-filters, sst-basic-blocks, simde), `MPK4` (open-mpk4) and `MI` (eurorack with stmlib cloned into
it), compiles the engine, the display and the TIDES view to WebAssembly and writes one self-contained
`web/filter-lab.html`, which runs in an AudioWorklet.

A prebuilt `web/filter-lab.html` is checked in, so the browser version runs without any checkout: open it in a
browser and press Play.
