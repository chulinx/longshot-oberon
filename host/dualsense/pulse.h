/* (longshot) Pulse of Time: full DualSense support on PS5 (haptics, adaptive triggers, lightbar).
   Ported in C++ from Balemuni/pulse-of-time (GPL-3.0-or-later), adapted to run inside Longshot Oberon:
   game state and sound are read in-process, haptics play on the console's pad vibration audio port, triggers
   through scePadSetTriggerEffect and the lightbar through scePadSetLightBar.
   HOS_PULSE=0 turns it off. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Starts the Pulse daemon + haptic output when the game's audio renderer is up (idempotent). */
void pulse_start(void);
/* Stops the threads and gives the controller back (trigger and lightbar reset). */
void pulse_shutdown(void);
/* nn_audio output hook: the final stereo game mix, 48 kHz S16 (channels: 2 or 6; L/R taken from 0/1). */
void pulse_audio_capture(const int16_t *pcm, int frames, int channels);
#ifdef __cplusplus
}
#endif
