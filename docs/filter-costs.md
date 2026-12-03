# What each sst-filters model costs

Measured on the host (x86-64, SSE, one core) with `fbench` (see below): ns per sample per voice, the cutoff swept and
resonance 0.4, best of three runs. "1 voice/unit" is how a filter runs alone (one lane of sst's four-wide unit used,
as the VCF tracks do); "4 voices/unit" is how osc440's voices run since they are packed four to a unit (SstQuad).
The Pi 4's Cortex-A72 runs the same code through NEON (simde): the ratios should hold, the absolute numbers will be
several times larger.

| #  | Model                                     | 1 voice/unit | x cheapest | 4 voices/unit |
|----|-------------------------------------------|-------------:|-----------:|--------------:|
| 4  | Vintage Ladder - Runge-Kutta              | 347.2 | 20.1 | 91.3 |
| 21 | Tri-pole LLL (out 3)                      | 325.2 | 18.8 | 85.6 |
| 22 | Tri-pole LHL (out 2)                      | 309.5 | 17.9 | 81.3 |
| 5  | Vintage Ladder - Huovilainen (bass comp)  | 193.4 | 11.2 | 52.7 |
| 20 | Cascade SVF LP driven                     |  75.9 |  4.4 | 23.8 |
| 6  | Vintage Ladder - Huovilainen 2010         |  59.0 |  3.4 | 19.4 |
| 24 | Resonance Warp LP - tanh x4               |  56.5 |  3.3 | 19.2 |
| 17 | OB-Xd Xpander phaser 3                    |  55.3 |  3.2 | 21.4 |
| 16 | OB-Xd Xpander HP2+LP1                     |  55.3 |  3.2 | 21.3 |
| 15 | OB-Xd Xpander LP4                         |  55.1 |  3.2 | 21.4 |
| 14 | OB-Xd 24 dB LP                            |  54.9 |  3.2 | 21.5 |
| 8  | Diode Ladder 12 dB                        |  54.5 |  3.2 | 18.8 |
| 7  | Diode Ladder 24 dB (TB-303-ish)           |  54.4 |  3.1 | 19.0 |
| 11 | K35 HP (MS-20) heavy                      |  47.1 |  2.7 | 16.9 |
| 23 | Cutoff Warp LP - OJD x3                   |  45.0 |  2.6 | 17.6 |
| 10 | K35 LP (MS-20) extreme                    |  43.9 |  2.5 | 16.4 |
| 9  | K35 LP (MS-20) moderate                   |  43.8 |  2.5 | 16.4 |
| 13 | OB-Xd 12 dB BP                            |  34.9 |  2.0 | 13.3 |
| 12 | OB-Xd 12 dB LP pushed (SEM-ish)           |  34.8 |  2.0 | 13.2 |
| 3  | Legacy Ladder 24 dB                       |  33.3 |  1.9 | 13.7 |
| 27 | Comb + 100%                               |  28.9 |  1.7 | 12.7 |
| 2  | LP 24 dB driven                           |  24.6 |  1.4 | 12.4 |
| 25 | BP 24 dB driven                           |  24.6 |  1.4 | 12.5 |
| 26 | Notch 12 dB                               |  24.5 |  1.4 | 12.2 |
| 1  | LP 12 dB (Vember SVF)                     |  23.7 |  1.4 | 10.6 |
| 19 | Cytomic SVF BP                            |  19.4 |  1.1 | 10.3 |
| 18 | Cytomic SVF LP                            |  17.3 |  1.0 |  9.3 |

(# is the model's number on the page and the display, 1-based; the engine's index is # - 1.)

The three outliers - the Runge-Kutta ladder and the two tri-poles - cost 18-20 times the Cytomic SVF; the Huovilainen
"bass comp" ladder, filter 2 in most scenes, 11 times. Everything else is within 1-4.4 times the cheapest.

Packed four to a unit the filters cost 2-4 times less per voice, but only when the four lanes are busy: a unit
costs the same with one voice in it. In the scenes osc440's units run 1.75-2.75 voices on average (osc440's
allocator spreads notes over its voices so released tails keep ringing).

## In the scenes

Callgrind, the first 6 s of each scene (instructions, including about 0.35 G of start-up: `fl_init`, the scene, the
sample demos):

| Scene        | at first | four voices / unit | + filter 2 on model 6 | + the rest (below) |
|--------------|---------:|-------------------:|----------------------:|-------------------:|
| Lofi hip hop | 3.30 G   | 2.81 G             | 2.49 G                | 2.09 G             |
| Boom bap     |          |                    |                       | 2.25 G             |
| Deep house   |          |                    |                       | 1.19 G             |
| Dub techno   |          |                    |                       | 2.19 G             |
| Ambient      | 4.21 G   | 3.39 G             | 2.89 G                | 2.12 G             |
| Trip hop     |          |                    |                       | 2.47 G             |
| Acid         |          |                    |                       | 0.60 G             |
| Modal        |          |                    |                       | 2.43 G             |

"The rest", each measured on its own:

- the quad wrapper without a branch per lane and sample, and the lanes that sit out restored with one masked blend
  per register instead of lane by lane (its own cost 477 M -> 113 M instructions in Ambient; output unchanged);
- `-O3` for the engine (3-7 % fewer instructions; output unchanged);
- a release ends at -60 dB instead of -80 dB (`OSC440_ENV_SILENT`, Pyoko only): the last quarter of each tail,
  60 dB under the note, is not rendered (Ambient about -10 %);
- osc440 gives a new note a silent free voice in the fullest group of four (`OSC440_DENSE_VOICES`, Pyoko only), so
  the filter units run fuller; a voice still ringing is taken only when no other is free (5-8 %).

Wall clock on the host, share of one core (noisy, +-10 %): Ambient 26 % at first -> about 6.5 %, Lofi 12 % ->
about 4.5 %. Model 6 plays louder than model 5 here; the scenes' osc440 volumes and the lofi scene's Vinyl Sim input
were lowered to keep their levels and clipping where they were.

The SP-303 Vinyl Sim runs its 286-step DSP program bit-exact; only 18 of its coefficients move (the knobs). The
other 268 are now constants in its generated code, C++ and JavaScript alike (`core/fx/gen_vinyl.py`), and 105 of
them are 0, so their multiply-adds disappear: the Vinyl Sim alone 1.9 times faster in C++ (862 M -> 404 M
instructions in Lofi), the same output to the bit; Lofi 2.09 G -> 1.61 G. The page's JavaScript copy gains less (the
JIT folded some of it already).

osc440's oscillators, the same output each time:
- the wavetables' 6-point Lagrange interpolation is three SMLADs on the M33, emulated with plain multiplies elsewhere;
  on the Pi it is now one NEON dot product (SSE2 on a PC): Ambient's oscillators 672 M -> 552 M;
- a sine or a triangle whose pulse width is exactly 0.5 (the default) for the block skips its phase-distortion
  divides (a division by 0.5 is exact, the compiler folds it);
- a sine without hard sync works out its phases first (with FM, and where it wraps for an oscillator it syncs), then
  its shapes in a loop the compiler vectorizes: `fast_sin_cycles` and the phase distortion are branch-free now (the
  same values), and the engine builds with `-fno-trapping-math` (no value changes; GCC may then compute both sides
  of a select). Lofi's oscillators 397 M -> 208 M.

- a wavetable read that falls on a wave (a third of them in the scenes) skips the second wave's interpolation
  (a + (b - a) * 0 is a); a wavetable whose position does not move in the block looks its wave up once, not per
  sample; the band-limited level is picked again only when the pitch or the table changes.

Lofi 1.61 G -> 1.41 G, Ambient 2.12 G -> 1.85 G; osc440's oscillators in Ambient 672 M -> 420 M, in Lofi
397 M -> 208 M.

What is left in them: the wavetable reads themselves (a gather per sample), the triangle's corner corrections - a
few percent each. Then the Vinyl Sim's remaining 1,500 integer operations a sample.

## Reproducing

```sh
g++ -std=c++20 -O2 -fno-exceptions -DTEST -DOSC440_SST_FILTERS -msse4.1 -Icore -Ithird_party/pico-osc440/src \
  -I$LIBS/sst-filters/include -I$LIBS/sst-basic-blocks/include -I$LIBS/simde \
  host/fbench.cpp third_party/pico-osc440/src/synth/sst_filter.cpp -o fbench && ./fbench
```

## Beads and the modal voice (Elements)

16 s of each, callgrind instructions.

Beads costs the same whatever plays, about 42 M instructions a second (950 a sample), all the time it is on: 673 M in
16 s of Dub techno (15 % of the engine), 677 M of Ambient (12 %); its granular part 300 M, its reverb 239 M, the
rest (grain triggers, delay, mix) about 135 M. Off, it costs nothing (five of the scenes).

The modal voice (track 7) runs Elements at 32 kHz, resampled to 44.1 kHz, and is skipped while silent (no gate and
0.5 s under -100 dB). Track 7 alone, struck 3 times a bar, about 60 % of the time sounding:

| Resonator model | 16 s       | of which the resonator   |
|-----------------|-----------:|--------------------------|
| Modal           | 1.94 G     | 1.54 G (64 modes + 8 bowed waveguides per sample) |
| String          | 0.53 G     | 0.11 G (the string)      |
| Strings         | 0.98 G     | 0.56 G                   |

Its reverb is 157 M, the exciter 57 M, the resampling about 65 M. The modal model is the dearest: every mode runs on
every sample whatever the patch, and the 8 bowed waveguides run even with the bow at 0. In the Modal scene it is 0.52
of its 2.43 G. Untouched for now (Elements is unmodified); a copy whose modes run four to a SIMD register, with the
bowed modes skipped while the bow is silent, would roughly halve it.


## The track effects

Dub techno with four inserts on (a compressor, a drive, a bit crusher and a filter), sends to both, 6 s: the inserts
128 M instructions (about 21 M a second), the reverb 73 M and the delay with it 118 M (about 20 M a second). The
compressor computes its gain every 8 samples, ramped (a log and a power per 8 samples instead of per sample). The
sends are skipped while nothing is sent to them and their tails have died away (12 s under -100 dB); an insert that
is off costs nothing.

Routing every track through its own buffer, its inserts, level, pan and sends changed no sample of the eight scenes
(16-bit output) before they were given effects.

The buses, send C and the master compressor: a bus that no track uses is skipped, one in use costs its two inserts
and a mix of its buffer; the chorus send is skipped like the others while silent (three interpolated taps a side
when on); the master compressor is the insert's compressor on the mix, and costs nothing when off. Deep house (30 s,
the master compressed) renders in the same time as before within this PC's noise. The six scenes without them are
unchanged sample for sample; with them on, the four-core split still equals one core, one block later.

## The Pi 4's cores

Each 32-frame block: core 0 runs the sequencing (`fl_render_begin`), then three jobs (`fl_render_job`) run at once -
osc440 A on core 1, osc440 B on core 2, the drum machines, basses and modal voice on core 0 - then core 0 mixes them
in the slots' order with the samplers and Beads (`fl_render_end`), and core 3 runs the master - the sends' returns,
the limit, the Vinyl Sim - one block behind (`fl_render_master`), while the next block renders. The jobs share
nothing they write (the drum machines' scratch and the quad filter's scratch were made per machine / per call for
this). The drums and the modal voice stay one job, in their order, because Plaits' drums and Elements draw from
stmlib's one random generator; Beads, which draws from it too, stays on core 0 after the jobs. So the output is the
one-core output, sample for sample, one block (0.7 ms) later: `MC=1 ./host/render` runs the same split on threads,
and all eight scenes check out.

Where the work goes (callgrind, 6 s, instructions): Dub techno - the jobs 0.86 G (osc440 A 0.59 G), the rest 0.79 G
(the Vinyl Sim 0.40 G, Beads 0.25 G); Ambient - the jobs 1.31 G (both osc440s), the rest 0.44 G (Beads 0.25 G);
Modal - the jobs 1.81 G (osc440 A 1.04 G, the modal voice 0.52 G), the rest 0.54 G (the Vinyl Sim 0.40 G). With the
master on core 3, the longest core's share is about osc440 A's, or core 0's sequencing, third job, samplers and
Beads, whichever is longer. On this PC's shared threads the split renders 1.3-1.8x faster; the Pi's own cores, not
shared with anything, should do better - its DSP load line now reports the longest core's share of real time.

## Beads at its codec's rate

Beads now runs at its quality setting's codec rate (24 / 32 / 48 kHz) with a windowed-sinc resampler on each side
(about 30 taps down, 16 up, from a table). Ambient (Beads on, digital, 48 kHz), 30 s on this PC: 1.25 s instead of
1.11 s - Beads processes 9 % more frames and the two resamplers cost the rest. Dirty tape and vintage digital now cost
less than before (24 and 32 kHz). The scenes without Beads render as before; the four-core split still equals one core.
