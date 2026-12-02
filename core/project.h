// project.h - a Pyoko project as one file: every control of every track (the machines in the slots, their inserts and
// sends, the buses, the master, the four patterns with their steps and locks, the chain, the LFOs, osc440's
// parameters, the samplers', drums', basses', the modal voice's, Marbles', Tides', the shift register's, Beads', the
// Vinyl Sim's), three names (the project's and the two samples') and the two samplers' audio. The browser page and
// the Pi write the same files: the page downloads / opens them, the Pi keeps them on its SD card.
//
// The file: "PYOKOPRJ", a version (u32), then chunks: a tag (4 bytes), a size (u32), its data. Little-endian.
//   PARM  records of 8 bytes: family (u8), index (u8), key (u16), value (f32) - each a setter call, applied in order
//   NAME  3 x 32 bytes, zero-padded: the project, sampler A's sample, sampler B's
//   SMPA  sampler A's audio, mono int16 at the engine's rate (SMPB: sampler B's)
//   END   (size 0)
// A loader skips chunks it does not know and records whose keys a setter ignores, so later versions stay readable.
//
// Both directions stream through one buffer (pyoko_proj_buf()), so a project with minutes of samples never has to be
// in memory twice:
//   saving   pyoko_proj_save_begin (); then n = pyoko_proj_save_next () until 0: each time n bytes in the buffer
//   loading  pyoko_proj_load_begin (); copy up to pyoko_proj_buf_size () bytes into the buffer and call
//            pyoko_proj_load_feed (n), again until the file ends; then pyoko_proj_load_end (): 1 loaded, 0 not a
//            project (the engine then is as it was, unless the header was good: then it is reset)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint8_t *pyoko_proj_buf(void);
int pyoko_proj_buf_size(void);
char *pyoko_proj_name(int i);		// 0 the project, 1 sampler A's sample, 2 sampler B's: 32 bytes, set before saving

void pyoko_proj_save_begin(void);
int pyoko_proj_save_next(void);

void pyoko_proj_load_begin(void);
int pyoko_proj_load_feed(int n);	// 0 when the file is not a project
int pyoko_proj_load_end(void);

#ifdef __cplusplus
}
#endif
