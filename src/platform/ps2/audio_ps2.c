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

/* audsrv est configuré en 48000 Hz stéréo 16 bits : chemin natif, sans upsampler
 * interne (celui d'audsrv à 22050 Hz mono lit hors du ringbuf). Le mixeur reste à
 * 22050 Hz mono ; on rééchantillonne ici (interpolation linéaire, point fixe 16.16)
 * et on duplique L=R. Tout est statique (zéro malloc). */
#define PS2_AUDIO_OUT_RATE        48000
#define PS2_AUDIO_MAX_OUT_FRAMES  960   /* 48000 / 50 Hz (PAL) */
#define PS2_AUDIO_SRC_MAX         520   /* ~442 échantillons source + report + marge */
#define PS2_AUDIO_STEP            ((int32_t)(((int64_t)DCG_AUDIO_SAMPLE_RATE << 16) / PS2_AUDIO_OUT_RATE))
#define PS2_AUDIO_QUEUE_LOW       2048  /* octets : en dessous, on produit une 2e trame */
#define PS2_AUDIO_QUEUE_HIGH      8192  /* octets : au dessus, on saute la trame */

static bool    g_ps2_audio_ready = false;
static int16_t g_ps2_src[PS2_AUDIO_SRC_MAX];
static int16_t g_ps2_out[PS2_AUDIO_MAX_OUT_FRAMES * 2];
static int     g_ps2_src_have = 1;   /* g_ps2_src[0] = dernier échantillon reporté */
static int32_t g_ps2_pos = 0;        /* position fractionnaire (16.16) dans g_ps2_src */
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
    g_ps2_src[0] = 0;
    g_ps2_src_have = 1;
    g_ps2_pos = 0;

    if (ps2_load_audio_modules() && audsrv_init() == 0) {
        fmt.bits = 16;
        fmt.freq = PS2_AUDIO_OUT_RATE;
        fmt.channels = 2;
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

/* Produit et envoie `n` trames stéréo 48 kHz. */
static void ps2_audio_push(int n) {
    int needed = (int)(((int64_t)g_ps2_pos + (int64_t)(n - 1) * PS2_AUDIO_STEP) >> 16) + 2;
    int i, consumed, keep;
    int32_t pos;

    if (needed > PS2_AUDIO_SRC_MAX) needed = PS2_AUDIO_SRC_MAX;
    if (needed > g_ps2_src_have) {
        audio_mixer_render(g_ps2_src + g_ps2_src_have, needed - g_ps2_src_have);
        g_ps2_src_have = needed;
    }

    pos = g_ps2_pos;
    for (i = 0; i < n; i++) {
        int idx = pos >> 16;
        int32_t frac = pos & 0xFFFF;
        int32_t a, b;
        int16_t v;
        if (idx + 1 >= g_ps2_src_have) idx = g_ps2_src_have - 2;
        a = g_ps2_src[idx];
        b = g_ps2_src[idx + 1];
        v = (int16_t)(a + (((b - a) * frac) >> 16));
        g_ps2_out[i * 2] = v;
        g_ps2_out[i * 2 + 1] = v;
        pos += PS2_AUDIO_STEP;
    }

    /* Reporte les échantillons source non consommés en tête de tampon. */
    consumed = pos >> 16;
    if (consumed > g_ps2_src_have - 1) consumed = g_ps2_src_have - 1;
    keep = g_ps2_src_have - consumed;
    for (i = 0; i < keep; i++) g_ps2_src[i] = g_ps2_src[consumed + i];
    g_ps2_src_have = keep;
    g_ps2_pos = pos - (consumed << 16);

    audsrv_play_audio((const char *)g_ps2_out, n * 4);
}

void audio_update(void) {
    int n, queued;
    if (!g_ps2_audio_ready) return;

    /* 48000/60 = 800, 48000/50 = 960 trames : toujours entier. */
    g_ps2_sample_accum += PS2_AUDIO_OUT_RATE;
    n = g_ps2_sample_accum / g_ps2_refresh_hz;
    g_ps2_sample_accum -= n * g_ps2_refresh_hz;
    if (n > PS2_AUDIO_MAX_OUT_FRAMES) n = PS2_AUDIO_MAX_OUT_FRAMES;

    /* Régulation : évite le blocage/le débordement si trop rempli, et comble
     * les sous-alimentations. */
    queued = audsrv_queued();
    if (queued > PS2_AUDIO_QUEUE_HIGH || audsrv_available() < n * 4) return;
    ps2_audio_push(n);
    if (queued < PS2_AUDIO_QUEUE_LOW && audsrv_available() >= n * 4) {
        ps2_audio_push(n);
    }
}
