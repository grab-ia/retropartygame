#ifndef DCG_AUDIO_H
#define DCG_AUDIO_H

#include "core/types.h"

typedef enum dcg_sfx_id_t {
    SFX_MENU_MOVE = 0,
    SFX_MENU_CONFIRM,
    SFX_COUNTDOWN_TICK,
    SFX_COUNTDOWN_GO,
    SFX_HIT_BUMP,
    SFX_DASH,
    SFX_PICKUP,
    SFX_FALL_OUT,
    SFX_WIN_FANFARE,
    SFX_LASER_DUEL,
    SFX_BUZZER_FAIL,
    SFX_COUNT
} dcg_sfx_id_t;

bool audio_init(void);
void audio_shutdown(void);
void audio_play_sfx(dcg_sfx_id_t id, float volume, float pitch);
void audio_update(void);

#endif /* DCG_AUDIO_H */
