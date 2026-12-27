#include "core/audio.h"
#include "core/game.h"
#include "core/platform.h"
#include "core/render3d.h"
#include "minigames/registry.h"
#include "platform/pc/pc_internal.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int run_smoke_test(dcg_game_t *game, int total_frames) {
    int f;
    int mg_cnt = mg_registry_count();
    int stages = 2 + mg_cnt;
    int per_stage;
    dcg_input_t input;

    if (total_frames < stages * 10) {
        total_frames = stages * 10;
    }
    per_stage = total_frames / stages;
    input_init(&input);
    r3d_pc_set_smoke_verify(true);

    for (f = 0; f < total_frames; ++f) {
        int stage = f / per_stage;
        int stage_f = f % per_stage;
        int non_black = 0;
        unsigned int gl_err = 0u;

        platform_poll_input(&input);
        if (stage_f == 0) {
            if (stage == 0) {
                game->screen = SCREEN_TITLE;
            } else if (stage <= mg_cnt) {
                const dcg_minigame_t *mg = mg_registry_get(stage - 1);
                if (!mg || !game_launch_minigame_by_id(game, mg->id, true)) {
                    fprintf(stderr, "Smoke test failed to launch minigame %d\n", stage - 1);
                    return 1;
                }
            } else {
                game->screen = SCREEN_PODIUM;
                game->screen_timer = 0.0f;
            }
        }

        /* Keep all 4 players as bots during smoke test so AI exercises gameplay */
        for (int p = 0; p < DCG_MAX_PLAYERS; ++p) {
            game->players[p].is_bot = true;
        }

        game_update(game, &input, DCG_FIXED_DT);
        game_render(game);
        r3d_end_frame();

        if (!r3d_pc_get_smoke_status(&non_black, &gl_err)) {
            fprintf(stderr, "Smoke test FAILED at frame %d (stage=%d): non_black=%d gl_err=0x%x\n",
                    f, stage, non_black, gl_err);
            return 1;
        }
    }

    printf("SMOKE TEST PASSED: %d frames across %d stages (Title + %d minigames + Podium), GL_NO_ERROR\n",
           total_frames, stages, mg_cnt);
    return 0;
}

int main(int argc, char **argv) {
    const char *launch_id = NULL;
    int width = 960;
    int height = 720;
    int smoke_frames = 0;
    int i;
    dcg_game_t game;
    dcg_input_t input;
    uint64_t prev_ms;
    float accum = 0.0f;
    int fps_frames = 0;
    uint64_t fps_timer_ms;
    int exit_code = 0;

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--minigame") == 0 && i + 1 < argc) {
            launch_id = argv[++i];
        } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            width = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
            height = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--smoke-test") == 0) {
            smoke_frames = (i + 1 < argc && argv[i + 1][0] != '-') ? atoi(argv[++i]) : 180;
        }
    }

    if (!platform_init("DreamCastagne", width, height)) {
        return 1;
    }
    if (!r3d_init()) {
        platform_shutdown();
        return 1;
    }
    if (!r3d_assets_init()) {
        r3d_shutdown();
        platform_shutdown();
        return 1;
    }
    audio_init();

    game_init(&game, 0x20261213u);
    input_init(&input);

    if (launch_id) {
        if (!game_launch_minigame_by_id(&game, launch_id, false)) {
            fprintf(stderr, "Unknown minigame id '%s'\n", launch_id);
        }
    }

    if (smoke_frames > 0) {
        exit_code = run_smoke_test(&game, smoke_frames);
    } else {
        prev_ms = platform_get_time_ms();
        fps_timer_ms = prev_ms;
        game.last_fps = 60;

        while (!input.quit_requested) {
            uint64_t now_ms = platform_get_time_ms();
            float frame_dt = (float)(now_ms - prev_ms) / 1000.0f;
            prev_ms = now_ms;
            if (frame_dt > 0.1f) frame_dt = 0.1f;
            if (frame_dt < 0.0f) frame_dt = 0.0f;
            accum += frame_dt;

            {
                /* #45 : au-delà de 60 Hz (écran 120/144 Hz, vsync coupée), certaines frames
                 * n'exécutent aucun pas fixe. Le front « pressed » calculé par
                 * input_update_pad() à la frame suivante écrasait alors l'appui : menus
                 * capricieux. Les fronts non consommés sont reportés jusqu'au prochain pas. */
                uint32_t carry_pressed[DCG_MAX_PLAYERS], carry_released[DCG_MAX_PLAYERS];
                bool carry_debug = input.toggle_debug;
                uint32_t carry_bots = input.toggle_bot_mask;
                for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
                    carry_pressed[i] = input.pads[i].pressed;
                    carry_released[i] = input.pads[i].released;
                }
                platform_poll_input(&input);
                for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
                    input.pads[i].pressed |= carry_pressed[i];
                    input.pads[i].released |= carry_released[i];
                }
                input.toggle_debug = input.toggle_debug || carry_debug;
                input.toggle_bot_mask |= carry_bots;
            }
            while (accum >= DCG_FIXED_DT) {
                game_update(&game, &input, DCG_FIXED_DT);
                /* Clear edge-triggered bits between multiple fixed steps in one frame */
                for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
                    input.pads[i].pressed = 0u;
                    input.pads[i].released = 0u;
                }
                input.toggle_debug = false;
                input.toggle_bot_mask = 0u;
                accum -= DCG_FIXED_DT;
            }

            audio_update();
            game_render(&game);
            r3d_end_frame();

            ++fps_frames;
            if (now_ms - fps_timer_ms >= 500u) {
                uint64_t elapsed_ms = now_ms - fps_timer_ms;
                game.last_fps = (int)(((uint64_t)fps_frames * 1000u + elapsed_ms / 2u) / elapsed_ms);
                fps_frames = 0;
                fps_timer_ms = now_ms;
            }
            /* Only yield if VSync is disabled (uncapped >500 FPS); sleeping after VSync causes
             * 15.6 ms timer-resolution frame drops on Windows. */
            if (frame_dt < 0.002f && accum < DCG_FIXED_DT) {
                SDL_Delay(1);
            }
        }
    }

    game_shutdown(&game);
    audio_shutdown();
    r3d_assets_shutdown();
    r3d_shutdown();
    platform_shutdown();
    return exit_code;
}
