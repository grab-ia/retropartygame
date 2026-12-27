#include "core/audio.h"
#include "core/audio_synth.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

static SDL_AudioDeviceID g_dev = 0;
static bool g_audio_open = false;

static void sdl_audio_callback(void *userdata, Uint8 *stream, int len) {
    int samples = len / (int)sizeof(int16_t);
    (void)userdata;
    audio_mixer_render((int16_t *)stream, samples);
}

bool audio_init(void) {
    SDL_AudioSpec want;
    SDL_AudioSpec have;

    if (!audio_synth_init()) {
        return false;
    }

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "Audio init warning (continuing muted): %s\n", SDL_GetError());
        return true;
    }

    memset(&want, 0, sizeof(want));
    want.freq = DCG_AUDIO_SAMPLE_RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = sdl_audio_callback;

    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (g_dev == 0) {
        fprintf(stderr, "Audio open warning (continuing muted): %s\n", SDL_GetError());
        return true;
    }

    g_audio_open = true;
    SDL_PauseAudioDevice(g_dev, 0);
    return true;
}

void audio_shutdown(void) {
    if (g_audio_open && g_dev != 0) {
        SDL_CloseAudioDevice(g_dev);
        g_dev = 0;
        g_audio_open = false;
    }
    audio_synth_shutdown();
}

void audio_play_sfx(dcg_sfx_id_t id, float volume, float pitch) {
    static Uint32 s_last_ms[SFX_COUNT] = {0};
    if (id >= 0 && id < SFX_COUNT &&
        id != SFX_COUNTDOWN_GO && id != SFX_MENU_CONFIRM && id != SFX_WIN_FANFARE) {
        Uint32 now = SDL_GetTicks();
        if (now - s_last_ms[id] < 50u) {
            return; /* Skip mutex lock on duplicate bot SFX spam */
        }
        s_last_ms[id] = now;
    }
    if (g_audio_open && g_dev != 0) {
        SDL_LockAudioDevice(g_dev);
        audio_mixer_play(id, volume, pitch);
        SDL_UnlockAudioDevice(g_dev);
    } else {
        audio_mixer_play(id, volume, pitch);
    }
}

void audio_update(void) {
    /* Driven asynchronously by SDL audio callback */
}
