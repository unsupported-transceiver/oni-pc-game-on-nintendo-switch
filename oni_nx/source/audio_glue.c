/* audio_glue.c -- the strong implementations of the shim's weak
 * oni_audio_out_* hooks: the engine's 48 kHz stereo output goes to the
 * runtime's audout glue. MIT.
 */
#include <stdint.h>

#include "rt_audout.h"

int oni_audio_out_open(void) { return rt_audout_open(); }

long oni_audio_out_rate(void) { return (long)rt_audout_rate(); }

int oni_audio_out_submit(const int16_t *frames, int nframes) {
  /* the shim always hands exactly RT_AUDOUT_FRAMES frames per call */
  return rt_audout_submit(frames);
}

/* frames ticked by the shim at every presented frame (swap); read by the
 * watchdog through main.c */
unsigned long oni_frames_presented = 0;
void oni_frame_presented(void) { oni_frames_presented++; }
