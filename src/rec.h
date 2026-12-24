/* What is played, to the card: brickio's recorder (wavrec.h), fed with the mix as it is heard.
 * rec/JAFFEDRONE_nnn.wav, and with rec_strings a mono file for each string beside it.
 *
 * The audio thread asks rec_begin at the start of a block and gives the block to rec_block; neither locks,
 * allocates or waits. */
#pragma once
#include <stdint.h>

#define REC_MAX 2048    /* frames a block, at most */
extern int rec_strings; /* the next recording has each string on its own, too (main thread) */

/* main thread, without the engine's lock (it makes the files). 1: said in msg, 0: nothing to say */
void rec_toggle(char *msg, int n);
int rec_poll(char *msg, int n); /* one has ended: what came of it */

enum { REC_MIX = 1, REC_LANES = 2 };
int rec_begin(void); /* what this block is wanted for: REC_* or 0 */
/* the drone's mix; the inputs' sound added to it (stereo, or NULL); the strings' lanes (NS a frame, or NULL); the
 * music's place after the block and how far it goes in a frame, as the engine counts them */
void rec_block(int want, const int16_t *mix, const float *inputs, const float *lanes, int frames, int rate, double pos,
               double per_frame);
