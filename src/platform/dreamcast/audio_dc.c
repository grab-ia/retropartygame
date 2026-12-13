#include "core/audio.h"
#include "core/audio_synth.h"

#include <dc/sound/sound.h>
#include <dc/sound/stream.h>
#include <string.h>

static snd_stream_hnd_t g_stream = SND_STREAM_INVALID;
static int16_t          g_pcm_buf[2048];
static bool             g_dc_audio_ready = false;

static void *dc_stream_callback(snd_stream_hnd_t hnd, int smp_req, int *smp_recv) {
    int max_bytes = (int)sizeof(g_pcm_buf);
    int bytes = (smp_req <= max_bytes) ? smp_req : max_bytes;
    int frames = bytes / (int)sizeof(int16_t);
    (void)hnd;
    audio_mixer_render(g_pcm_buf, frames);
    *smp_recv = frames * (int)sizeof(int16_t);
    return g_pcm_buf;
}

bool audio_init(void) {
    if (!audio_synth_init()) {
        return false;
    }
    if (snd_stream_init() < 0) {
        return true;
    }
    g_stream = snd_stream_alloc(dc_stream_callback, 4096);
    if (g_stream != SND_STREAM_INVALID) {
        snd_stream_start(g_stream, DCG_AUDIO_SAMPLE_RATE, 0);
        g_dc_audio_ready = true;
    }
    return true;
}

void audio_shutdown(void) {
    if (g_dc_audio_ready && g_stream != SND_STREAM_INVALID) {
        snd_stream_stop(g_stream);
        snd_stream_destroy(g_stream);
        g_stream = SND_STREAM_INVALID;
        g_dc_audio_ready = false;
    }
    snd_stream_shutdown();
    audio_synth_shutdown();
}

void audio_play_sfx(dcg_sfx_id_t id, float volume, float pitch) {
    audio_mixer_play(id, volume, pitch);
}

void audio_update(void) {
    if (g_dc_audio_ready && g_stream != SND_STREAM_INVALID) {
        snd_stream_poll(g_stream);
    }
}
