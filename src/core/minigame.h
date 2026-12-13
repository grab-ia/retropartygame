#ifndef DCG_MINIGAME_H
#define DCG_MINIGAME_H

#include "core/input.h"
#include "core/math3d.h"
#include "core/types.h"

#define DCG_MINIGAME_STATE_MAX 65536

typedef struct dcg_minigame_result_t {
    bool    finished;
    int32_t scores[DCG_MAX_PLAYERS];       /* Minigame-specific score or metric */
    uint8_t rank[DCG_MAX_PLAYERS];         /* 1 = first place .. 4 = last place */
    int32_t award_points[DCG_MAX_PLAYERS]; /* Party points awarded (10 / 6 / 3 / 1) */
} dcg_minigame_result_t;

typedef struct dcg_minigame_ctx_t {
    dcg_player_info_t    *players;
    uint8_t               player_count;
    float                 elapsed_time;
    float                 duration_limit;
    dcg_rng_t             rng;
    dcg_minigame_result_t result;
    void                 *state;
    size_t                state_capacity;
} dcg_minigame_ctx_t;

typedef struct dcg_minigame_t {
    const char  *id;
    const char  *title;
    const char  *subtitle;
    const char  *controls_hint;
    float        default_duration;
    r3d_color_t  theme_color;
    void (*init)(dcg_minigame_ctx_t *ctx);
    void (*update)(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt);
    void (*render)(const dcg_minigame_ctx_t *ctx);
    void (*cleanup)(dcg_minigame_ctx_t *ctx);
    size_t       state_size;
} dcg_minigame_t;

/* Computes 1..N ranks and party points from res->scores, handling ties cleanly */
void dcg_compute_rankings_from_scores(dcg_minigame_result_t *res, bool higher_is_better);
void dcg_compute_rankings_count(dcg_minigame_result_t *res, int player_count, bool higher_is_better);

#endif /* DCG_MINIGAME_H */
