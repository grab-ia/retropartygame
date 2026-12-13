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
    game.last_fps = 60;

    while (!input.quit_requested) {
        uint64_t now_ms = platform_get_time_ms();
        float frame_dt = (float)(now_ms - prev_ms) / 1000.0f;
        prev_ms = now_ms;
        if (frame_dt <= 0.0f || frame_dt > 0.1f) {
            frame_dt = DCG_FIXED_DT;
        }
        accum += frame_dt;

        platform_poll_input(&input);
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
    }

    game_shutdown(&game);
    audio_shutdown();
    r3d_assets_shutdown();
    r3d_shutdown();
    platform_shutdown();
    return 0;
}
