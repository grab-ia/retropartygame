#ifndef DCG_MINIGAME_REGISTRY_H
#define DCG_MINIGAME_REGISTRY_H

#include "core/minigame.h"

int                   mg_registry_count(void);
const dcg_minigame_t *mg_registry_get(int index);
const dcg_minigame_t *mg_registry_find(const char *id);

/* Global AI bot difficulty (defaults to MG_BOT_EASY so humans can win fairly) */
typedef enum mg_bot_diff_t {
    MG_BOT_EASY = 0,
    MG_BOT_NORMAL = 1,
    MG_BOT_HARD = 2,
    MG_BOT_DIFF_COUNT = 3
} mg_bot_diff_t;

mg_bot_diff_t mg_bot_get_difficulty(void);
void          mg_bot_set_difficulty(mg_bot_diff_t diff);
const char   *mg_bot_difficulty_name(mg_bot_diff_t diff);
float         mg_bot_speed_scale(void);
float         mg_bot_skill(void);
float         mg_bot_action_chance(void);
void          mg_bot_temper_move(float *ax, float *az, int idx, float t);

#endif /* DCG_MINIGAME_REGISTRY_H */
