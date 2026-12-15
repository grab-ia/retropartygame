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
    bool         active;
    dcg_sfx_id_t sfx;
    uint32_t     pos_fp;   /* Q16.16 sample cursor */
    uint32_t     step_fp;  /* Q16.16 pitch step (65536 = 1.0x) */
    int32_t      vol_q8;   /* Q8 volume gain (256 = 1.0f) */
} synth_voice_t;

typedef enum bgm_track_id_t {
    BGM_TRACK_MENU = 0,
    BGM_TRACK_ACTION,
    BGM_TRACK_VICTORY,
    BGM_TRACK_COUNT
} bgm_track_id_t;

typedef struct bgm_state_t {
    bgm_track_id_t track;
    int            step;
    int32_t        step_samples_rem;
    int32_t        env_div;
    uint32_t       lead_ph;
    uint32_t       lead_inc;
    int32_t        lead_env;
    uint32_t       arp_ph;
    uint32_t       arp_inc;
    int32_t        arp_env;
    uint32_t       bass_ph;
    uint32_t       bass_inc;
    int32_t        bass_env;
    uint32_t       kick_ph;
    uint32_t       kick_inc;
    int32_t        kick_env;
    int32_t        hat_env;
    uint32_t       lfsr;
    int16_t        noise_hold;
} bgm_state_t;

static synth_sfx_t   g_sfx[SFX_COUNT];
static synth_voice_t g_voices[DCG_AUDIO_MAX_VOICES];
static bgm_state_t   g_bgm;
static bool          g_synth_ready = false;

/* Precomputed Q32 phase increments at 22050 Hz for C2..B5 (48 semitones) */
static const uint32_t BGM_NOTE_INC_Q32[48] = {
    /* Octave 2 (0..11) */
    0x00C265DBu, 0x00CDF517u, 0x00DA3449u, 0x00E72DE9u,
    0x00F4ED0Du, 0x01037D73u, 0x0112EB8Du, 0x01234489u,
    0x01349660u, 0x0146EFDDu, 0x015A60ADu, 0x016EF96Eu,
    /* Octave 3 (12..23) */
    0x0184CBB7u, 0x019BEA2Eu, 0x01B46893u, 0x01CE5BD3u,
    0x01E9DA1Au, 0x0206FAE6u, 0x0225D71Au, 0x02468913u,
    0x02692CC0u, 0x028DDFB9u, 0x02B4C15Bu, 0x02DDF2DCu,
    /* Octave 4 (24..35) */
    0x0309976Eu, 0x0337D45Bu, 0x0368D125u, 0x039CB7A6u,
    0x03D3B434u, 0x040DF5CDu, 0x044BAE34u, 0x048D1225u,
    0x04D2597Fu, 0x051BBF73u, 0x056982B5u, 0x05BBE5B7u,
    /* Octave 5 (36..47) */
    0x06132EDCu, 0x066FA8B7u, 0x06D1A24Au, 0x07396F4Bu,
    0x07A76869u, 0x081BEB99u, 0x08975C67u, 0x091A244Au,
    0x09A4B2FFu, 0x0A377EE6u, 0x0AD3056Bu, 0x0B77CB6Eu
};

#define BGM_REST (-1)
#define BGM_LEN  32

/* Track 0: Cheerful Party Menu Groove (128 BPM, C major) */
static const int8_t BGM_MENU_LEAD[BGM_LEN] = {
    28, -1, 31, -1, 36, -1, 31, 28,  26, -1, 29, -1, 33, -1, 31, -1,
    33, -1, 36, -1, 40, -1, 36, 33,  31, -1, 29, 28, 26, -1, 31, -1
};
static const int8_t BGM_MENU_ARP[BGM_LEN] = {
    24, 28, 31, 28, 24, 28, 31, 28,  19, 23, 26, 23, 19, 23, 26, 23,
    21, 24, 28, 24, 21, 24, 28, 24,  17, 21, 24, 21, 19, 23, 26, 23
};
static const int8_t BGM_MENU_BASS[BGM_LEN] = {
    12, -1, 12, 24, 12, -1, 19, -1,   7, -1,  7, 19,  7, -1, 14, -1,
     9, -1,  9, 21,  9, -1, 16, -1,   5, -1, 17, -1,  7, -1, 19, -1
};

/* Track 1: High-Energy Minigame Action (148 BPM, A minor) */
static const int8_t BGM_ACT_LEAD[BGM_LEN] = {
    33, -1, 36, -1, 40, 38, 36, -1,  35, -1, 38, -1, 43, 40, 38, -1,
    33, 36, 40, -1, 45, -1, 43, 40,  41, -1, 40, 38, 36, -1, 35, -1
};
static const int8_t BGM_ACT_ARP[BGM_LEN] = {
    21, 24, 28, 33, 21, 24, 28, 33,  19, 23, 26, 31, 19, 23, 26, 31,
    17, 21, 24, 29, 17, 21, 24, 29,  16, 19, 23, 28, 19, 23, 26, 31
};
static const int8_t BGM_ACT_BASS[BGM_LEN] = {
     9,  9, 21,  9,  9, 21,  9, 21,   7,  7, 19,  7,  7, 19,  7, 19,
     5,  5, 17,  5,  5, 17,  5, 17,   4,  4, 16,  4,  7,  7, 19,  7
};

/* Track 2: Podium Victory Fanfare Loop (134 BPM, F-G-C) */
static const int8_t BGM_VIC_LEAD[BGM_LEN] = {
    36, -1, 36, 38, 40, -1, 43, -1,  41, -1, 40, 38, 40, -1, 36, -1,
    33, -1, 36, -1, 38, -1, 41, -1,  40, 43, 40, 38, 36, -1, -1, -1
};
static const int8_t BGM_VIC_ARP[BGM_LEN] = {
    24, 28, 31, 36, 24, 28, 31, 36,  17, 21, 24, 29, 19, 23, 26, 31,
    21, 24, 28, 33, 17, 21, 24, 29,  19, 23, 26, 31, 24, 28, 31, 36
};
static const int8_t BGM_VIC_BASS[BGM_LEN] = {
    12, -1, 24, -1, 12, -1, 19, -1,   5, -1, 17, -1,  7, -1, 19, -1,
     9, -1, 21, -1,  5, -1, 17, -1,   7, -1, 19, -1, 12, -1, 19, -1
};

/* Drum bits per 16th step: bit 0 = kick, bit 1 = hihat/snare */
static const uint8_t BGM_DRUMS_MENU[BGM_LEN] = {
    1,0,2,0, 3,0,2,0, 1,0,2,0, 3,0,2,2,
    1,0,2,0, 3,0,2,0, 1,0,2,0, 3,2,2,0
};
static const uint8_t BGM_DRUMS_ACT[BGM_LEN] = {
    1,2,2,0, 3,0,2,1, 1,2,2,0, 3,2,2,2,
    1,2,2,0, 3,0,2,1, 1,2,3,0, 3,2,3,2
};
static const uint8_t BGM_DRUMS_VIC[BGM_LEN] = {
    1,0,2,0, 3,0,2,2, 1,0,2,0, 3,0,2,0,
    1,0,2,0, 3,0,2,2, 1,2,3,0, 1,0,0,0
};

static const int32_t BGM_STEP_SAMPLES[BGM_TRACK_COUNT] = {
    2584, /* ~128 BPM 16th note at 22050 Hz */
    2235, /* ~148 BPM 16th note at 22050 Hz */
    2468  /* ~134 BPM 16th note at 22050 Hz */
};

static void bgm_reset(bgm_track_id_t track) {
    g_bgm.track = track;
    g_bgm.step = 0;
    g_bgm.step_samples_rem = 0;
    g_bgm.env_div = 0;
    g_bgm.lead_env = 0;
    g_bgm.arp_env = 0;
    g_bgm.bass_env = 0;
    g_bgm.kick_env = 0;
    g_bgm.hat_env = 0;
    if (g_bgm.lfsr == 0u) g_bgm.lfsr = 0xACE1u;
}

static void bgm_trigger_step(void) {
    const int8_t *lead_pat;
    const int8_t *arp_pat;
    const int8_t *bass_pat;
    const uint8_t *drum_pat;
    int s = g_bgm.step;
    int8_t n_lead, n_arp, n_bass;
    uint8_t drm;

    if (g_bgm.track == BGM_TRACK_ACTION) {
        lead_pat = BGM_ACT_LEAD;
        arp_pat  = BGM_ACT_ARP;
        bass_pat = BGM_ACT_BASS;
        drum_pat = BGM_DRUMS_ACT;
    } else if (g_bgm.track == BGM_TRACK_VICTORY) {
        lead_pat = BGM_VIC_LEAD;
        arp_pat  = BGM_VIC_ARP;
        bass_pat = BGM_VIC_BASS;
        drum_pat = BGM_DRUMS_VIC;
    } else {
        lead_pat = BGM_MENU_LEAD;
        arp_pat  = BGM_MENU_ARP;
        bass_pat = BGM_MENU_BASS;
        drum_pat = BGM_DRUMS_MENU;
    }

    n_lead = lead_pat[s];
    n_arp  = arp_pat[s];
    n_bass = bass_pat[s];
    drm    = drum_pat[s];

    if (n_lead >= 0 && n_lead < 48) {
        g_bgm.lead_inc = BGM_NOTE_INC_Q32[n_lead];
        g_bgm.lead_env = 1280;
    }
    if (n_arp >= 0 && n_arp < 48) {
        g_bgm.arp_inc = BGM_NOTE_INC_Q32[n_arp];
        g_bgm.arp_env = 680;
    }
    if (n_bass >= 0 && n_bass < 48) {
        g_bgm.bass_inc = BGM_NOTE_INC_Q32[n_bass];
        g_bgm.bass_env = 1480;
    }
    if (drm & 1u) {
        g_bgm.kick_ph = 0u;
        g_bgm.kick_inc = 0x02600000u; /* ~130 Hz pitch-drop kick */
        g_bgm.kick_env = 1350;
    }
    if (drm & 2u) {
        g_bgm.hat_env = 640;
    }

    g_bgm.step = (s + 1) % BGM_LEN;
    g_bgm.step_samples_rem = BGM_STEP_SAMPLES[g_bgm.track];
}

static int32_t bgm_render_sample(void) {
    int32_t out = 0;
    uint32_t t;

    if (g_bgm.step_samples_rem <= 0) {
        bgm_trigger_step();
    }
    --g_bgm.step_samples_rem;

    /* Update envelopes and kick pitch sweep every 64 samples (pure integer) */
    if (++g_bgm.env_div >= 64) {
        g_bgm.env_div = 0;
        g_bgm.lead_env = (g_bgm.lead_env * 234) >> 8;
        g_bgm.arp_env  = (g_bgm.arp_env  * 210) >> 8;
        g_bgm.bass_env = (g_bgm.bass_env * 238) >> 8;
        g_bgm.kick_env = (g_bgm.kick_env * 195) >> 8;
        g_bgm.kick_inc -= g_bgm.kick_inc >> 4;
        g_bgm.hat_env  = (g_bgm.hat_env  * 180) >> 8;

        if (g_bgm.hat_env > 8) {
            uint32_t bit = ((g_bgm.lfsr >> 0) ^ (g_bgm.lfsr >> 2) ^
                            (g_bgm.lfsr >> 3) ^ (g_bgm.lfsr >> 5)) & 1u;
            g_bgm.lfsr = (g_bgm.lfsr >> 1) | (bit << 15);
            g_bgm.noise_hold = (g_bgm.lfsr & 1u) ? 1 : -1;
        }
    }

    if (g_bgm.lead_env > 4) {
        g_bgm.lead_ph += g_bgm.lead_inc;
        out += ((g_bgm.lead_ph >> 24) < 64u) ? g_bgm.lead_env : -g_bgm.lead_env;
    }
    if (g_bgm.arp_env > 4) {
        g_bgm.arp_ph += g_bgm.arp_inc;
        out += ((g_bgm.arp_ph >> 24) < 32u) ? g_bgm.arp_env : -g_bgm.arp_env;
    }
    if (g_bgm.bass_env > 4) {
        int32_t tri;
        g_bgm.bass_ph += g_bgm.bass_inc;
        t = g_bgm.bass_ph >> 24;
        tri = (t < 128u) ? ((int32_t)(t * 2u) - 128) : (383 - (int32_t)(t * 2u));
        out += (tri * g_bgm.bass_env) >> 7;
    }
    if (g_bgm.kick_env > 6) {
        int32_t ktri;
        g_bgm.kick_ph += g_bgm.kick_inc;
        t = g_bgm.kick_ph >> 24;
        ktri = (t < 128u) ? ((int32_t)(t * 2u) - 128) : (383 - (int32_t)(t * 2u));
        out += (ktri * g_bgm.kick_env) >> 7;
    }
    if (g_bgm.hat_env > 6) {
        uint32_t bit = ((g_bgm.lfsr >> 0) ^ (g_bgm.lfsr >> 2) ^
                        (g_bgm.lfsr >> 3) ^ (g_bgm.lfsr >> 5)) & 1u;
        g_bgm.lfsr = (g_bgm.lfsr >> 1) | (bit << 15);
        out += ((g_bgm.lfsr & 1u) ? g_bgm.hat_env : -g_bgm.hat_env) +
               g_bgm.noise_hold * (g_bgm.hat_env >> 2);
    }

    return out;
}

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
    memset(&g_bgm, 0, sizeof(g_bgm));
    g_bgm.lfsr = 0xACE1u;
    bgm_reset(BGM_TRACK_MENU);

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
    memset(&g_bgm, 0, sizeof(g_bgm));
    g_synth_ready = false;
}

void audio_mixer_play(dcg_sfx_id_t id, float volume, float pitch) {
    int i;
    int slot = -1;
    uint32_t best_pos = 0u;

    if (!g_synth_ready || id < 0 || id >= SFX_COUNT || !g_sfx[id].samples) {
        return;
    }

    /* Switch chiptune track on natural game-flow SFX cues (zero core header changes) */
    if (id == SFX_COUNTDOWN_GO && g_bgm.track != BGM_TRACK_ACTION &&
        pitch >= 0.95f && pitch <= 1.05f) {
        bgm_reset(BGM_TRACK_ACTION);
    } else if (id == SFX_WIN_FANFARE) {
        bgm_reset(BGM_TRACK_VICTORY);
    } else if (id == SFX_MENU_CONFIRM && g_bgm.track != BGM_TRACK_MENU &&
               pitch >= 0.95f && pitch <= 1.05f) {
        bgm_reset(BGM_TRACK_MENU);
    }

    for (i = 0; i < DCG_AUDIO_MAX_VOICES; ++i) {
        if (!g_voices[i].active) {
            slot = i;
            break;
        }
        if (g_voices[i].pos_fp >= best_pos) {
            best_pos = g_voices[i].pos_fp;
            slot = i;
        }
    }

    if (slot >= 0) {
        float clamped_pitch = dcg_clampf(pitch, 0.35f, 2.5f);
        float clamped_vol   = dcg_clampf(volume, 0.0f, 1.5f);
        g_voices[slot].active  = true;
        g_voices[slot].sfx     = id;
        g_voices[slot].pos_fp  = 0u;
        g_voices[slot].step_fp = (uint32_t)(clamped_pitch * 65536.0f + 0.5f);
        g_voices[slot].vol_q8  = (int32_t)(clamped_vol * 256.0f + 0.5f);
    }
}

/* Pure integer Q16.16/Q8 audio mixer + chiptune renderer (zero float ops, zero malloc) */
void audio_mixer_render(int16_t *out_mono, int frame_count) {
    int i, v;
    if (!out_mono || frame_count <= 0) return;

    if (!g_synth_ready) {
        memset(out_mono, 0, (size_t)frame_count * sizeof(int16_t));
        return;
    }

    for (i = 0; i < frame_count; ++i) {
        int32_t acc = bgm_render_sample();

        for (v = 0; v < DCG_AUDIO_MAX_VOICES; ++v) {
            synth_voice_t *vc = &g_voices[v];
            const synth_sfx_t *sfx;
            uint32_t idx0;
            int32_t s0, s1, frac, interp;

            if (!vc->active) continue;
            sfx = &g_sfx[vc->sfx];
            idx0 = vc->pos_fp >> 16;
            if ((int)idx0 >= sfx->length || !sfx->samples) {
                vc->active = false;
                continue;
            }
            s0 = (int32_t)sfx->samples[idx0];
            s1 = ((int)(idx0 + 1u) < sfx->length) ? (int32_t)sfx->samples[idx0 + 1u] : s0;
            frac = (int32_t)((vc->pos_fp >> 8) & 0xFFu);
            interp = (s0 * (256 - frac) + s1 * frac) / 256;
            acc += (interp * vc->vol_q8) / 256;
            vc->pos_fp += vc->step_fp;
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
