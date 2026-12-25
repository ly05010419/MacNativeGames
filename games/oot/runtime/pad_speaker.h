/* The sounds of what Link's hands do, also on a DualSense's speaker, as the Wii remote's did (runtime/pad_speaker.c). */
#pragma once
/* Any thread. The controller's sound device is open for it, at this rate; 0 closed. */
void pad_speaker_open(double rate);
int pad_speaker_active(void);
/* The mixer's thread, under its renderer's lock: a voice's samples as they leave its filters (slot: the voice's number,
   coefficients: the 16 of its DSP-ADPCM, volume: what the game plays it at), then the end of that frame. */
void pad_speaker_voice(int slot, const void *coefficients, const float *x, float volume, int frames);
void pad_speaker_frame(int frames, int rate);
/* The controller's audio thread: adds to channels 1 and 2 of its four. */
void pad_speaker_read(float *x, int frames);
