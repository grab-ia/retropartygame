#ifndef DCG_AUDIO_SYNTH_H
#define DCG_AUDIO_SYNTH_H

#include "core/audio.h"

#define DCG_AUDIO_SAMPLE_RATE 22050
#define DCG_AUDIO_MAX_VOICES  8

bool audio_synth_init(void);
void audio_synth_shutdown(void);
void audio_mixer_play(dcg_sfx_id_t id, float volume, float pitch);
void audio_mixer_render(int16_t *out_mono, int frame_count);

/* Exposed for unit testing */
int audio_synth_get_sfx_length(dcg_sfx_id_t id);
const int16_t *audio_synth_get_sfx_pcm(dcg_sfx_id_t id);

#endif /* DCG_AUDIO_SYNTH_H */
