#include "core/audio.h"
#include "core/audio_synth.h"

#include <audsrv.h>
#include <graph.h>
#include <kernel.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <tamtypes.h>

/* audsrv.irx embarqué dans l'ELF (généré par bin2c depuis $(PS2SDK)/iop/irx/audsrv.irx). */
extern unsigned char audsrv_irx[];
extern unsigned int  size_audsrv_irx;

/* 22050 Hz / 50 Hz (PAL) = 441 échantillons par frame : taille max du tampon. */
#define PS2_AUDIO_MAX_FRAME_SAMPLES 448

static bool    g_ps2_audio_ready = false;
static int16_t g_ps2_frame_pcm[PS2_AUDIO_MAX_FRAME_SAMPLES];
static int     g_ps2_refresh_hz = 60;
static int     g_ps2_sample_accum = 0;

static bool ps2_load_audio_modules(void) {
    int mod_res = -1;
    int id;

    /* LoadModuleBuffer est absent ou bogué dans les ROM d'origine : patch requis
     * avant SifExecModuleBuffer (ps2sdk ee/sbv). */
    sbv_patch_enable_lmb();

    if (SifLoadModule("rom0:LIBSD", 0, NULL) < 0) {
        return false;
    }
    id = SifExecModuleBuffer(audsrv_irx, size_audsrv_irx, 0, NULL, &mod_res);
    return id >= 0 && mod_res != 1; /* 1 = NO_RESIDENT_END : le module a refusé de rester chargé */
}

bool audio_init(void) {
    struct audsrv_fmt_t fmt;
    if (!audio_synth_init()) {
        return false;
    }

    g_ps2_refresh_hz = (graph_get_region() == GRAPH_MODE_PAL) ? 50 : 60;
    g_ps2_sample_accum = 0;

    if (ps2_load_audio_modules() && audsrv_init() == 0) {
        fmt.bits = 16;
        fmt.freq = DCG_AUDIO_SAMPLE_RATE;
        fmt.channels = 1;
        if (audsrv_set_format(&fmt) == 0) {
            audsrv_set_volume(MAX_VOLUME);
            g_ps2_audio_ready = true;
        } else {
            audsrv_quit();
        }
    }
    /* Repli silencieux si l'audio n'a pas pu démarrer (ARCHITECTURE.md §3). */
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
    int samples;
    if (!g_ps2_audio_ready) return;

    /* Échantillons par frame exacts sur la durée : 22050/60 = 367,5 (NTSC),
     * 22050/50 = 441 (PAL). L'accumulateur répartit le reste entre les frames. */
    g_ps2_sample_accum += DCG_AUDIO_SAMPLE_RATE;
    samples = g_ps2_sample_accum / g_ps2_refresh_hz;
    g_ps2_sample_accum -= samples * g_ps2_refresh_hz;
    if (samples > PS2_AUDIO_MAX_FRAME_SAMPLES) samples = PS2_AUDIO_MAX_FRAME_SAMPLES;

    audio_mixer_render(g_ps2_frame_pcm, samples);
    audsrv_play_audio((const char *)g_ps2_frame_pcm, samples * (int)sizeof(int16_t));
}
