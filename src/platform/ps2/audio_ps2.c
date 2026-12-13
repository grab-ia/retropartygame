#include "core/audio.h"
#include "core/audio_synth.h"

#include <audsrv.h>
#include <tamtypes.h>

static bool    g_ps2_audio_ready = false;
static int16_t g_ps2_frame_pcm[384];

bool audio_init(void) {
    struct audsrv_fmt_t fmt;
    if (!audio_synth_init()) {
        return false;
    }
    if (audsrv_init() == 0) {
        fmt.bits = 16;
        fmt.freq = DCG_AUDIO_SAMPLE_RATE;
        fmt.channels = 1;
        if (audsrv_set_format(&fmt) == 0) {
            audsrv_set_volume(MAX_VOLUME);
            g_ps2_audio_ready = true;
        }
    }
    return true;
}

void audio_shutdown(void) {
    if (g_ps2_audio_ready) {
        audsrv_quit();
        g_ps2_audio_ready = false;
    }
    audio_synth_shutdown();
}

void audio_play_sfx(dcg_sfx_id_t id, float volume, float pitch) {
    audio_mixer_play(id, volume, pitch);
}

void audio_update(void) {
    if (!g_ps2_audio_ready) return;
    /* 22050 / 60 = 367.5 -> 368 mono 16-bit samples per NTSC frame */
    audio_mixer_render(g_ps2_frame_pcm, 368);
    audsrv_play_audio((const char *)g_ps2_frame_pcm, 368 * (int)sizeof(int16_t));
}
