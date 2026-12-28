/*
 * The audio bridge between the Cannonball sound engine and pico_shared's sinks.
 * See port/audio.cpp.
 */

#pragma once

// Mix one engine frame (YM2151 + SegaPCM) into the ring. Call at the ENGINE
// rate, right after osoundint.tick().
void outrun_audio_frame(void);

// Drain the ring into whichever sink this board has. Call every DISPLAYED
// frame, so a 30 Hz burst is spread over the 60 Hz output.
void outrun_audio_pump(void);

void outrun_audio_reset(void);

// Feed the Fruit Jam VU meter from the ring when it is enabled in the settings.
// Call from core0 every DISPLAYED frame; a no-op on boards without the meter.
void outrun_audio_vu_feed(void);

/* Hand the sound chain to core1, paced by the display frame counter, so audio
 * keeps its rate no matter what core0's renderer manages. HSTX only - the
 * PicoDVI path has no equivalent spare-cycle hook. */
void outrun_audio_start_core1(void);

/* Stops the sound chain and returns when core1 has left it; false lets it go on
 * where it was. While the settings menu is open: the menu writes its own sounds
 * (the button clicks, the Volume tune) to the same sink from core0, and two
 * cores must not write to it at once. It also keeps core1 out of the sound
 * engine while Reset Game initialises that. */
void outrun_audio_pause(bool pause);

/* Diagnostics, reset on each read. `pushed` should settle at the sample rate
 * (44100/s); `starved` climbing is the sink running dry, which is what bad
 * sound sounds like. */
void outrun_audio_stats(uint32_t *pushed, uint32_t *dropped, uint32_t *starved, uint32_t *level);
