#ifndef EMERICK_PLAYER_H
#define EMERICK_PLAYER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Plays a dynamic song that Emerick's dynamic.export wrote. Every call runs on the caller's thread, and one player takes
   calls from one thread at a time. emerick_player_render neither allocates nor locks once emerick_player_play returned,
   so it is safe in an audio callback; the other calls can allocate, so they belong between renders. Calls that return
   int return 0 on success and -1 on an error, which emerick_player_last_error describes until the next call. A NULL
   player makes them return -1, and the getters NULL or 0. */
typedef struct EmerickPlayer EmerickPlayer; /* NOLINT(modernize-use-using): the header is C */

/* Reads the manifest.json text. Returns NULL on an error and writes its message to error, cut to error_size bytes. */
EmerickPlayer* emerick_player_create(const char* manifest_json, char* error, size_t error_size);
void emerick_player_destroy(EmerickPlayer* player);

double emerick_player_sample_rate(const EmerickPlayer* player);
/* The audio files the manifest names, which each need their decoded audio before the song plays. */
size_t emerick_player_audio_count(const EmerickPlayer* player);
const char* emerick_player_audio_name(const EmerickPlayer* player, size_t index);
/* Copies frames interleaved frames of channels channels, at the song's sample rate. Each file takes its audio once. */
int emerick_player_set_audio(EmerickPlayer* player, const char* name, const float* samples, size_t frames,
                             int channels, double sample_rate);

/* Starts a part, by id or name, from its start. */
int emerick_player_play(EmerickPlayer* player, const char* part);
int emerick_player_stop(EmerickPlayer* player);
/* Starts a part like emerick_player_play while nothing plays. While a part plays, the change waits for when, one of
   "now", "beat", "bar" or "end" (the part's end), and via, a part to play once on the way, may be NULL. */
int emerick_player_request(EmerickPlayer* player, const char* part, const char* when, const char* via);
/* Sends a game event. Returns 1 when a trigger moves playback, 0 when nothing changes and -1 on an error. */
int emerick_player_event(EmerickPlayer* player, const char* event);
/* Sets a game parameter, by id or name, clamped to its range. */
int emerick_player_set_param(EmerickPlayer* player, const char* param, double value);
/* Seeds the draw of follow actions, so the same seed gives the same walk through the parts. */
void emerick_player_set_seed(EmerickPlayer* player, uint64_t seed);
/* Writes frames interleaved stereo frames to out. */
int emerick_player_render(EmerickPlayer* player, float* out, size_t frames);

int emerick_player_playing(const EmerickPlayer* player);
/* The id of the part that plays, or NULL. */
const char* emerick_player_playing_part(const EmerickPlayer* player);
/* The id of the part a waiting change leads to, or NULL. */
const char* emerick_player_queued_part(const EmerickPlayer* player);
/* The playhead in the song's ticks, 960 to a quarter note, as the parts' ranges count them, or 0 while nothing plays. */
int64_t emerick_player_position_ticks(const EmerickPlayer* player);
/* The tick at which a waiting change plays, in the same ticks, or -1 while none waits. */
int64_t emerick_player_queued_at_ticks(const EmerickPlayer* player);
const char* emerick_player_last_error(const EmerickPlayer* player);

#ifdef __cplusplus
}
#endif

#endif
