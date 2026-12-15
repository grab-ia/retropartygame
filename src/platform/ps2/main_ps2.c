#include "core/audio.h"
#include "core/game.h"
#include "core/platform.h"
#include "core/render3d.h"

#include <kernel.h>
#include <sifrpc.h>
#include <tamtypes.h>

int main(int argc, char **argv) {
    /* static : ~66 Ko (buffer d'état mini-jeu), plus que la pile principale KallistiOS (64 Ko, #43). */
    static dcg_game_t game;
    dcg_input_t input;
    uint64_t prev_ms;
    uint64_t fps_timer_ms;
    int fps_frames = 0;
    float accum = 0.0f;
    int i;

    (void)argc;
    (void)argv;

    SifInitRpc(0);

    if (!platform_init("DreamCastagne", 640, 448)) {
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

    game_init(&game, (uint32_t)platform_get_time_ms() ^ 0x952000u);
    input_init(&input);

    prev_ms = platform_get_time_ms();
    fps_timer_ms = prev_ms;
    game.last_fps = 60;

    while (!input.quit_requested) {
        uint64_t now_ms = platform_get_time_ms();
        float frame_dt = (float)(now_ms - prev_ms) / 1000.0f;
        prev_ms = now_ms;
        if (frame_dt <= 0.0f || frame_dt > 0.1f) {
            frame_dt = DCG_FIXED_DT;
        }
        accum += frame_dt;

        {
            /* Report des fronts non consommés (cf. main_pc.c #45) : si aucune étape fixe
             * ne s'exécute cette trame (frame < 1/60 s, PAL 50 Hz, jitter), le prochain
             * input_update_pad() écraserait pressed/released. */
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

        /* FPS réels toutes les 500 ms (même calcul que main_dc.c). */
        ++fps_frames;
        if (now_ms >= fps_timer_ms + 500u) {
            uint64_t elapsed_ms = now_ms - fps_timer_ms;
            if (elapsed_ms > 0u) {
                game.last_fps = (int)(((uint64_t)fps_frames * 1000u + elapsed_ms / 2u) / elapsed_ms);
            }
            fps_frames = 0;
            fps_timer_ms = now_ms;
        }
    }

    game_shutdown(&game);
    audio_shutdown();
    r3d_assets_shutdown();
    r3d_shutdown();
    platform_shutdown();
    return 0;
}
