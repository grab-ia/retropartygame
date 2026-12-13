#ifndef DCG_GAME_H
#define DCG_GAME_H

#include "core/input.h"
#include "core/minigame.h"

typedef enum dcg_screen_t {
    SCREEN_TITLE = 0,
    SCREEN_MENU,
    SCREEN_MINIGAME_INTRO,
    SCREEN_MINIGAME_PLAY,
    SCREEN_MINIGAME_RESULTS,
    SCREEN_PODIUM
} dcg_screen_t;

typedef struct dcg_game_t {
    dcg_screen_t        screen;
    dcg_player_info_t   players[DCG_MAX_PLAYERS];
    int                 active_player_count;

    /* Menu & tournament progression */
    int                 menu_cursor;
    int                 menu_scroll;
    int                 selected_minigame;
    bool                party_mode;
    int                 party_round;
    int                 party_total_rounds;
    int                 party_order[16];
    int                 pause_cursor;
    bool                paused;
    bool                show_debug;

    /* Global timers & animation state */
    float               screen_timer;
    float               global_time;
    int                 intro_countdown_stage;
    bool                score_committed;
    uint32_t            seed_counter;
    int                 last_fps;

    /* Active minigame runtime */
    const dcg_minigame_t *active_mg;
    dcg_minigame_ctx_t    mg_ctx;
    uint8_t               mg_state_buf[DCG_MINIGAME_STATE_MAX];
} dcg_game_t;

void game_init(dcg_game_t *game, uint32_t seed);
void game_shutdown(dcg_game_t *game);
void game_update(dcg_game_t *game, const dcg_input_t *input, float dt);
void game_render(const dcg_game_t *game);

void game_set_player_count(dcg_game_t *game, int count);
bool game_launch_minigame_by_id(dcg_game_t *game, const char *id, bool skip_intro);
void game_start_party_tour(dcg_game_t *game);

#endif /* DCG_GAME_H */
