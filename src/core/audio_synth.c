#include "core/audio_synth.h"
#include "core/math3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct synth_sfx_t {
    int16_t *samples;
    int      length;
} synth_sfx_t;

typedef struct synth_voice_t {
    bool        active;
    dcg_sfx_id_t sfx;
    float       pos;
    float       step;
    float       volume;
} synth_voice_t;

static synth_sfx_t   g_sfx[SFX_COUNT];
static synth_voice_t g_voices[DCG_AUDIO_MAX_VOICES];
static bool          g_synth_ready = false;

static float osc_square(float phase) {
    float p = phase - floorf(phase);
    return (p < 0.5f) ? 1.0f : -1.0f;
}

static float osc_triangle(float phase) {
    float p = phase - floorf(phase);
    return (p < 0.5f) ? (4.0f * p - 1.0f) : (3.0f - 4.0f * p);
}

static float osc_sine(float phase) {
    return sinf(phase * DCG_TAU);
}

static void build_sfx(dcg_sfx_id_t id, float dur_sec,
                      void (*gen)(float t, float norm_t, float *phase, uint32_t *lfsr, float *out)) {
    int len = (int)(dur_sec * (float)DCG_AUDIO_SAMPLE_RATE);
    int16_t *buf;
    int i;
    float phase = 0.0f;
    uint32_t lfsr = 0xACE1u;

    if (len < 64) len = 64;
    buf = (int16_t *)calloc((size_t)len, sizeof(int16_t));
    if (!buf) return;

    for (i = 0; i < len; ++i) {
        float t = (float)i / (float)DCG_AUDIO_SAMPLE_RATE;
        float norm_t = (float)i / (float)len;
        float sample = 0.0f;
        gen(t, norm_t, &phase, &lfsr, &sample);
        if (i < 64) {
            sample *= (float)i / 64.0f;
        }
        if (len - i < 128) {
            sample *= (float)(len - i) / 128.0f;
        }
        sample = dcg_clampf(sample, -1.0f, 1.0f);
        buf[i] = (int16_t)(sample * 24000.0f);
    }

    g_sfx[id].samples = buf;
    g_sfx[id].length = len;
}

static uint32_t step_noise(uint32_t *lfsr) {
    uint32_t bit = ((*lfsr >> 0) ^ (*lfsr >> 2) ^ (*lfsr >> 3) ^ (*lfsr >> 5)) & 1u;
    *lfsr = (*lfsr >> 1) | (bit << 15);
    return *lfsr;
}

static void gen_menu_move(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    *ph += (640.0f + 240.0f * nt) / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_triangle(*ph) * (1.0f - nt) * 0.55f;
}

static void gen_menu_confirm(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = (nt < 0.45f) ? 523.25f : 783.99f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_square(*ph) * (1.0f - nt * 0.85f) * 0.42f;
}

static void gen_countdown_tick(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    *ph += 440.0f / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_square(*ph) * 0.4f + osc_sine(*ph) * 0.6f) * expf(-nt * 5.0f) * 0.6f;
}

static void gen_countdown_go(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = (nt < 0.3f) ? 880.0f : 1046.5f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_square(*ph) * 0.5f + osc_triangle(*ph * 0.5f) * 0.5f) * (1.0f - nt * 0.7f) * 0.65f;
}

static void gen_hit_bump(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t;
    float freq = 180.0f * (1.0f - nt * 0.7f);
    float n = ((float)(step_noise(l) & 255u) / 128.0f) - 1.0f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.65f + n * 0.35f) * expf(-nt * 6.0f) * 0.8f;
}

static void gen_dash(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t;
    float n = ((float)(step_noise(l) & 255u) / 128.0f) - 1.0f;
    *ph += (320.0f + 560.0f * nt) / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_triangle(*ph) * 0.5f + n * 0.5f) * (1.0f - nt) * 0.6f;
}

static void gen_pickup(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = (nt < 0.35f) ? 659.25f : ((nt < 0.7f) ? 880.0f : 1318.5f);
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_triangle(*ph) * (1.0f - nt * 0.5f) * 0.65f;
}

static void gen_fall_out(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t;
    float freq = 580.0f * powf(0.18f, nt);
    float n = ((float)(step_noise(l) & 255u) / 128.0f) - 1.0f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.7f + n * 0.25f * nt) * (1.0f - nt * 0.5f) * 0.7f;
}

static void gen_win_fanfare(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    static const float notes[4] = { 523.25f, 659.25f, 783.99f, 1046.50f };
    int idx = (int)(nt * 4.0f);
    float local;
    if (idx > 3) idx = 3;
    local = nt * 4.0f - (float)idx;
    *ph += notes[idx] / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_square(*ph) * 0.4f + osc_triangle(*ph) * 0.6f) * (1.0f - local * 0.35f) * 0.6f;
}

static void gen_laser_duel(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = 1400.0f * expf(-nt * 3.2f) + 180.0f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_square(*ph) * (1.0f - nt * 0.75f) * 0.55f;
}

static void gen_buzzer_fail(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    *ph += 115.0f / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_square(*ph) * 0.6f + osc_square(*ph * 1.06f) * 0.4f) * (1.0f - nt * 0.4f) * 0.55f;
}

bool audio_synth_init(void) {
    if (g_synth_ready) {
        return true;
    }
    memset(g_sfx, 0, sizeof(g_sfx));
    memset(g_voices, 0, sizeof(g_voices));

    build_sfx(SFX_MENU_MOVE,      0.06f, gen_menu_move);
    build_sfx(SFX_MENU_CONFIRM,   0.16f, gen_menu_confirm);
    build_sfx(SFX_COUNTDOWN_TICK, 0.14f, gen_countdown_tick);
    build_sfx(SFX_COUNTDOWN_GO,   0.26f, gen_countdown_go);
    build_sfx(SFX_HIT_BUMP,       0.18f, gen_hit_bump);
    build_sfx(SFX_DASH,           0.18f, gen_dash);
    build_sfx(SFX_PICKUP,         0.20f, gen_pickup);
    build_sfx(SFX_FALL_OUT,       0.48f, gen_fall_out);
    build_sfx(SFX_WIN_FANFARE,    0.68f, gen_win_fanfare);
    build_sfx(SFX_LASER_DUEL,     0.22f, gen_laser_duel);
    build_sfx(SFX_BUZZER_FAIL,    0.30f, gen_buzzer_fail);

    g_synth_ready = true;
    return true;
}

void audio_synth_shutdown(void) {
    int i;
    if (!g_synth_ready) return;
    for (i = 0; i < SFX_COUNT; ++i) {
        free(g_sfx[i].samples);
        g_sfx[i].samples = NULL;
        g_sfx[i].length = 0;
    }
    memset(g_voices, 0, sizeof(g_voices));
    g_synth_ready = false;
}

void audio_mixer_play(dcg_sfx_id_t id, float volume, float pitch) {
    int i;
    int slot = -1;
    float best_pos = -1.0f;

    if (!g_synth_ready || id < 0 || id >= SFX_COUNT || !g_sfx[id].samples) {
        return;
    }

    for (i = 0; i < DCG_AUDIO_MAX_VOICES; ++i) {
        if (!g_voices[i].active) {
            slot = i;
            break;
        }
        if (g_voices[i].pos > best_pos) {
            best_pos = g_voices[i].pos;
            slot = i;
        }
    }

    if (slot >= 0) {
        g_voices[slot].active = true;
        g_voices[slot].sfx    = id;
        g_voices[slot].pos    = 0.0f;
        g_voices[slot].step   = dcg_clampf(pitch, 0.35f, 2.5f);
        g_voices[slot].volume = dcg_clampf(volume, 0.0f, 1.5f);
    }
}

void audio_mixer_render(int16_t *out_mono, int frame_count) {
    int i, v;
    if (!out_mono || frame_count <= 0) return;

    if (!g_synth_ready) {
        memset(out_mono, 0, (size_t)frame_count * sizeof(int16_t));
        return;
    }

    for (i = 0; i < frame_count; ++i) {
        int32_t acc = 0;
        for (v = 0; v < DCG_AUDIO_MAX_VOICES; ++v) {
            synth_voice_t *vc = &g_voices[v];
            const synth_sfx_t *sfx;
            int idx0;
            if (!vc->active) continue;
            sfx = &g_sfx[vc->sfx];
            idx0 = (int)vc->pos;
            if (idx0 >= sfx->length || !sfx->samples) {
                vc->active = false;
                continue;
            }
            acc += (int32_t)((float)sfx->samples[idx0] * vc->volume);
            vc->pos += vc->step;
        }
        if (acc > 32767) acc = 32767;
        if (acc < -32767) acc = -32767;
        out_mono[i] = (int16_t)acc;
    }
}

int audio_synth_get_sfx_length(dcg_sfx_id_t id) {
    if (id < 0 || id >= SFX_COUNT) return 0;
    return g_sfx[id].length;
}

const int16_t *audio_synth_get_sfx_pcm(dcg_sfx_id_t id) {
    if (id < 0 || id >= SFX_COUNT) return NULL;
    return g_sfx[id].samples;
}
