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
    BGM_TRACK_BOARD_TROPICAL,
    BGM_TRACK_BOARD_VOLCANO,
    BGM_TRACK_BOARD_COSMIC,
    BGM_TRACK_CYBER_ACTION,
    BGM_TRACK_RABBIDS_FUNK,
    BGM_TRACK_DISCO_FEVER,
    BGM_TRACK_VOLCANO_BRAWL,
    BGM_TRACK_CRYSTAL_STAR,
    BGM_TRACK_VICTORY,
    BGM_TRACK_COUNT
} bgm_track_id_t;

typedef struct bgm_state_t {
    bgm_track_id_t track;
    int            step;
    int32_t        step_samples_rem;
    int32_t        env_div;
    uint32_t       loop_count;
    uint32_t       vib_phase;

    /* Ch 1: PWM Lead with vibrato */
    uint32_t       lead_ph;
    uint32_t       lead_inc;
    int32_t        lead_env;

    /* Ch 2: Harmony / Pad pulse */
    uint32_t       harm_ph;
    uint32_t       harm_inc;
    int32_t        harm_env;

    /* Ch 3: Fast chiptune arpeggio */
    uint32_t       arp_ph;
    uint32_t       arp_inc;
    int32_t        arp_env;

    /* Ch 4: Triangle bass */
    uint32_t       bass_ph;
    uint32_t       bass_inc;
    int32_t        bass_env;

    /* Ch 5: Pitch-drop kick / tom */
    uint32_t       kick_ph;
    uint32_t       kick_inc;
    int32_t        kick_env;

    /* Ch 6: Snare + crisp hi-hat LFSR noise */
    int32_t        snare_env;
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
#define BGM_HOLD (-2)
#define BGM_LEN  64

typedef struct bgm_track_def_t {
    int32_t step_samples;
    uint8_t lead_duty;
    uint8_t harm_duty;
    uint8_t arp_duty;
    uint8_t vib_shift;       /* bigger = gentler vibrato */
    int16_t lead_peak;
    int16_t harm_peak;
    int16_t arp_peak;
    int16_t bass_peak;
    int16_t lead_dec;        /* /256 every 64 samples */
    int16_t harm_dec;
    int16_t arp_dec;
    int16_t bass_dec;
    uint32_t kick_start_inc;
    int8_t  lead[BGM_LEN];
    int8_t  harm[BGM_LEN];
    int8_t  arp[BGM_LEN];
    int8_t  bass[BGM_LEN];
    /* bit 0 = kick, bit 1 = hihat, bit 2 = snare, bit 3 = accent tom */
    uint8_t drums[BGM_LEN];
} bgm_track_def_t;

/* Note index helper: 0=C2, 12=C3, 24=C4, 36=C5, 47=B5 */
static const bgm_track_def_t BGM_TRACKS[BGM_TRACK_COUNT] = {
    /* 0: BGM_TRACK_MENU — Cheerful Retro Party Groove (~126 BPM, C major) */
    {
        2625, 96, 128, 48, 8, 940, 420, 460, 1260, 236, 244, 212, 238, 0x02600000u,
        {
            28,-2,31,-1, 36,-2,31,28,  26,-2,29,-1, 33,-2,31,-1,
            33,-2,36,-1, 40,-2,36,33,  31,-2,29,28, 26,-2,31,-1,
            36,-2,38,40, 43,-2,40,36,  33,-2,36,38, 41,-2,38,33,
            31,-2,35,38, 40,-2,38,36,  33,31,29,28, 26,-1,31,-2
        },
        {
            24,-2,-2,-2, -2,-2,-2,-2,  19,-2,-2,-2, -2,-2,-2,-2,
            21,-2,-2,-2, -2,-2,-2,-2,  17,-2,-2,-2, 19,-2,-2,-2,
            28,-2,-2,-2, -2,-2,-2,-2,  21,-2,-2,-2, -2,-2,-2,-2,
            23,-2,-2,-2, 24,-2,-2,-2,  21,-2,17,-2, 19,-2,-2,-1
        },
        {
            24,28,31,28, 24,28,31,36,  19,23,26,23, 19,23,26,31,
            21,24,28,24, 21,24,28,33,  17,21,24,21, 19,23,26,31,
            24,28,31,36, 24,28,31,36,  21,24,28,33, 17,21,24,29,
            19,23,26,31, 24,28,31,36,  17,21,24,29, 19,23,26,31
        },
        {
            12,-1,12,24, 12,-1,19,-1,   7,-1, 7,19,  7,-1,14,-1,
             9,-1, 9,21,  9,-1,16,-1,   5,-1,17,-1,  7,-1,19,-1,
            12,-1,19,-1, 12,-1,24,19,   9,-1,16,-1,  5,-1,17,-1,
             7,-1,14,-1, 12,-1,16,-1,   5,-1,17,-1,  7,11,14,19
        },
        {
            1,0,2,0, 5,0,2,0, 1,0,2,0, 5,0,2,2,
            1,0,2,0, 5,0,2,0, 1,0,2,0, 5,2,6,2,
            1,0,2,0, 5,0,2,1, 1,0,2,0, 5,0,2,0,
            1,0,2,2, 5,0,2,0, 1,2,6,0, 5,2,10,4
        }
    },

    /* 1: BGM_TRACK_BOARD_TROPICAL — Sunny Island Calypso (~118 BPM, F major) */
    {
        2803, 112, 128, 64, 9, 880, 410, 430, 1220, 232, 242, 206, 234, 0x02400000u,
        {
            29,-1,33,36, -1,38,36,33,  34,-1,38,41, -1,38,36,33,
            31,-1,34,38, -1,36,34,31,  29,-1,33,36, 33,-1,31,-1,
            41,-2,38,36, 33,-1,36,38,  41,-1,43,41, 38,-1,36,-1,
            34,-1,38,41, 40,-1,36,34,  33,-1,36,38, 36,-1,29,-2
        },
        {
            21,-2,-2,-2, -2,-2,-2,-2,  22,-2,-2,-2, -2,-2,-2,-2,
            19,-2,-2,-2, -2,-2,-2,-2,  21,-2,-2,-2, 24,-2,-2,-2,
            29,-2,-2,-2, 26,-2,-2,-2,  22,-2,-2,-2, -2,-2,-2,-2,
            22,-2,-2,-2, 24,-2,-2,-2,  21,-2,-2,-2, 24,-2,-2,-1
        },
        {
            17,21,24,29, 21,24,29,24,  22,26,29,34, 26,29,34,29,
            19,22,26,31, 24,28,31,36,  17,21,24,29, 24,28,31,36,
            29,24,21,17, 29,26,21,17,  34,29,26,22, 34,29,26,22,
            22,26,29,34, 24,28,31,36,  17,21,24,29, 29,24,21,17
        },
        {
            17,-1,-1,17, 24,-1,17,-1,  10,-1,-1,10, 17,-1,10,-1,
            19,-1,-1,19, 12,-1,19,-1,  17,-1,12,-1, 17,-1,12,-1,
             5,-1,-1,17, 12,-1,17,-1,  10,-1,-1,22, 17,-1,22,-1,
            10,-1,17,-1, 12,-1,19,-1,  17,-1,12,-1,  5,12,17,-1
        },
        {
            1,0,2,8, 0,2,5,0, 1,0,2,8, 0,2,5,2,
            1,0,2,8, 0,2,5,0, 1,2,8,0, 5,2,10,0,
            1,0,2,8, 1,2,5,0, 1,0,2,8, 0,2,5,2,
            1,0,2,8, 1,0,5,2, 1,8,2,8, 5,2,4,10
        }
    },

    /* 2: BGM_TRACK_BOARD_VOLCANO — Dramatic Lava March (~122 BPM, D minor) */
    {
        2711, 64, 96, 32, 9, 980, 440, 480, 1340, 238, 246, 214, 242, 0x02A00000u,
        {
            26,-2,29,-1, 33,-2,32,-1,  31,-2,29,-1, 28,-2,26,-1,
            26,-1,29,33, 38,-2,36,-1,  34,-2,33,-1, 31,-2,33,-2,
            38,-2,36,34, 33,-2,31,29,  34,-2,38,41, 40,-2,37,-2,
            38,-2,33,34, 31,-2,29,28,  26,-2,28,29, 33,-2,-1,-1
        },
        {
            14,-2,-2,-2, 17,-2,-2,-2,  15,-2,-2,-2, 13,-2,-2,-2,
            14,-2,-2,-2, 22,-2,-2,-2,  19,-2,-2,-2, 21,-2,-2,-2,
            26,-2,-2,-2, 21,-2,-2,-2,  22,-2,-2,-2, 25,-2,-2,-2,
            26,-2,-2,-2, 19,-2,-2,-2,  17,-2,-2,-2, 21,-2,-2,-1
        },
        {
            14,17,21,26, 14,17,21,26,  10,14,17,22,  9,13,16,21,
            14,17,21,26, 10,14,17,22,  19,22,26,31,  9,13,16,21,
            14,17,21,26, 17,21,24,29,  10,14,17,22, 13,16,21,25,
            14,17,21,26, 19,22,26,31,  14,17,21,26,  9,13,16,21
        },
        {
             2,-1, 2, 2, 14,-1, 2,-1,  10,-1,10,-1,  9,-1, 9,13,
             2,-1, 2,14, 10,-1,22,-1,   7,-1,19,-1,  9,-1,21, 9,
             2, 2,14,-1,  5, 5,17,-1,  10,10,22,-1,  9, 9,21,13,
             2,-1,14, 2,  7,-1,19, 7,   2,-1, 5,-1,  9,-1,21,-1
        },
        {
            1,0,1,2, 5,0,2,8, 1,0,1,2, 5,0,2,2,
            1,0,1,2, 5,0,8,0, 1,2,1,2, 5,2,6,10,
            1,1,2,0, 5,0,2,8, 1,1,2,0, 5,0,6,2,
            1,0,1,8, 5,0,2,1, 1,2,5,2, 9,4,6,10
        }
    },

    /* 3: BGM_TRACK_BOARD_COSMIC — Dreamy Synthwave Space (~116 BPM, E minor) */
    {
        2851, 128, 96, 40, 7, 860, 480, 470, 1280, 242, 248, 224, 240, 0x02200000u,
        {
            40,-2,-2,39, 35,-2,-2,31,  35,-2,38,-2, 40,-2,-2,-1,
            36,-2,-2,35, 31,-2,-2,28,  31,-2,35,-2, 33,-2,-2,-1,
            40,-2,43,-2, 47,-2,45,43,  42,-2,43,45, 47,-2,-2,-1,
            43,-2,40,-2, 38,-2,35,-2,  36,-2,38,40, 39,-2,-2,-1
        },
        {
            28,-2,-2,-2, -2,-2,-2,-2,  23,-2,-2,-2, -2,-2,-2,-2,
            24,-2,-2,-2, -2,-2,-2,-2,  26,-2,-2,-2, 21,-2,-2,-2,
            28,-2,-2,-2, -2,-2,-2,-2,  26,-2,-2,-2, 23,-2,-2,-2,
            24,-2,-2,-2, 26,-2,-2,-2,  24,-2,-2,-2, 23,-2,-2,-1
        },
        {
            16,19,23,28, 19,23,28,31,  19,23,26,31, 16,19,23,28,
            12,16,19,24, 16,19,24,28,  14,18,21,26, 11,15,18,23,
            16,23,28,31, 16,23,28,35,  14,21,26,33, 11,19,23,31,
            12,19,24,28, 14,21,26,30,  12,19,24,28, 11,15,18,23
        },
        {
             4,-1, 4,16,  4,-1,16, 4,   7,-1, 7,19,  4,-1,16,-1,
             0,-1, 0,12,  0,-1,12, 0,   2,-1, 2,14, 11,-1,11,-1,
             4,-1,16, 4,  4,-1,16,-1,   2,-1,14, 2, 11,-1,23,-1,
             0,-1,12, 0,  2,-1,14, 2,   0,-1,12,-1, 11,-1,15,-1
        },
        {
            1,0,2,0, 5,0,2,0, 1,0,2,0, 5,0,2,2,
            1,0,2,0, 5,0,2,0, 1,0,2,0, 5,2,2,8,
            1,0,2,0, 5,0,2,2, 1,0,2,0, 5,0,2,0,
            1,0,2,0, 5,0,2,2, 1,2,5,0, 2,8,6,2
        }
    },

    /* 4: BGM_TRACK_CYBER_ACTION — High-Energy Minigame Action (~148 BPM, A minor) */
    {
        2235, 64, 112, 32, 8, 980, 420, 500, 1360, 232, 242, 210, 236, 0x02800000u,
        {
            33,-1,36,-1, 40,38,36,-1,  35,-1,38,-1, 43,40,38,-1,
            33,36,40,-1, 45,-1,43,40,  41,-1,40,38, 36,-1,35,-1,
            45,-2,43,40, 41,-1,40,38,  40,-1,43,45, 47,-1,45,43,
            41,-1,38,41, 40,-1,36,33,  38,36,35,33, 35,-1,40,-1
        },
        {
            21,-2,-2,-2, -2,-2,-2,-2,  19,-2,-2,-2, -2,-2,-2,-2,
            17,-2,-2,-2, -2,-2,-2,-2,  16,-2,-2,-2, 19,-2,-2,-2,
            21,-2,-2,-2, 17,-2,-2,-2,  24,-2,-2,-2, 19,-2,-2,-2,
            17,-2,-2,-2, 21,-2,-2,-2,  26,-2,-2,-2, 28,-2,-2,-1
        },
        {
            21,24,28,33, 21,24,28,33,  19,23,26,31, 19,23,26,31,
            17,21,24,29, 17,21,24,29,  16,19,23,28, 19,23,26,31,
            21,24,28,33, 17,21,24,29,  24,28,31,36, 19,23,26,31,
            17,21,24,29, 21,24,28,33,  14,17,21,26, 16,20,23,28
        },
        {
             9, 9,21, 9,  9,21, 9,21,   7, 7,19, 7,  7,19, 7,19,
             5, 5,17, 5,  5,17, 5,17,   4, 4,16, 4,  7, 7,19, 7,
             9, 9,21, 9,  5, 5,17, 5,  12,12,24,12,  7, 7,19, 7,
             5, 5,17, 5,  9, 9,21, 9,   2, 2,14, 2,  4, 4,16,19
        },
        {
            1,2,2,0, 5,0,2,1, 1,2,2,0, 5,2,2,2,
            1,2,2,0, 5,0,2,1, 1,2,5,0, 5,2,3,2,
            1,2,2,1, 5,0,2,2, 1,2,2,1, 5,0,6,2,
            1,2,2,1, 5,2,2,1, 1,2,6,2, 5,4,11,4
        }
    },

    /* 5: BGM_TRACK_RABBIDS_FUNK — Bouncy Slap-Bass Party Funk (~132 BPM, G minor) */
    {
        2506, 48, 128, 32, 9, 960, 400, 460, 1400, 224, 232, 200, 228, 0x02700000u,
        {
            31,-1,34,36, -1,37,36,34,  31,-1,-1,38, -1,36,34,31,
            29,-1,31,34, -1,36,34,31,  36,-1,34,31, 29,-1,34,-1,
            43,-1,41,39, 38,-1,34,31,  36,-1,37,38, 41,-1,38,-1,
            43,-1,46,43, 41,-1,38,36,  34,-1,36,37, 38,-1,31,-1
        },
        {
            19,-2,-1,22, -2,-1,-1,-1,  19,-2,-1,26, -2,-1,-1,-1,
            17,-2,-1,22, -2,-1,-1,-1,  12,-2,-1,14, 15,-1,17,-1,
            22,-2,-1,26, -2,-1,-1,-1,  24,-2,-1,26, -2,-1,-1,-1,
            22,-2,-1,26, -2,-1,-1,-1,  15,-2,-1,17, 18,-1,19,-1
        },
        {
            19,22,26,31, 22,26,31,34,  19,22,26,31, 22,26,31,34,
            17,22,26,29, 17,22,26,29,  12,17,22,24, 14,17,21,26,
            19,22,26,31, 15,19,22,27,  17,21,24,29, 19,22,26,31,
            19,22,26,31, 15,19,22,27,  14,17,21,26, 14,18,21,26
        },
        {
             7, 7,-1,19,  7,-1,10,12,   7, 7,-1,19,  7,10,12,13,
             5, 5,-1,17,  5,-1, 8,10,   3,-1,15,-1,  5,-1,17,10,
             7,-1,19, 7,  3,-1,15, 3,   5,-1,17, 5,  7, 9,10,12,
             7,-1,19, 7,  3,-1,15, 3,   2,-1,14, 2,  7,10,12,14
        },
        {
            1,2,2,0, 5,0,2,8, 1,0,1,2, 5,2,2,2,
            1,2,2,0, 5,0,2,8, 1,2,2,0, 5,0,6,2,
            1,2,2,0, 5,0,2,1, 1,2,2,0, 5,2,2,8,
            1,2,2,1, 5,0,6,2, 1,8,5,2, 1,6,4,10
        }
    },

    /* 6: BGM_TRACK_DISCO_FEVER — EXACT 125.0 BPM four-on-the-floor (4*2646/22050 = 0.4800s/beat!) */
    {
        2646, 96, 128, 48, 8, 960, 440, 480, 1360, 232, 240, 212, 232, 0x02680000u,
        {
            36,-1,36,38, 40,-1,43,-1,  41,-1,40,38, 36,-1,33,-1,
            35,-1,38,41, 43,-1,41,38,  40,-1,43,45, 43,-1,40,-1,
            45,-1,45,43, 40,-1,36,-1,  41,-1,41,40, 38,-1,33,-1,
            43,-1,41,38, 40,-1,43,45,  47,-1,45,43, 40,-1,36,-1
        },
        {
            24,-1,28,-1, 24,-1,28,-1,  21,-1,24,-1, 21,-1,24,-1,
            23,-1,26,-1, 23,-1,26,-1,  24,-1,28,-1, 24,-1,28,-1,
            21,-1,24,-1, 21,-1,24,-1,  17,-1,21,-1, 17,-1,21,-1,
            19,-1,23,-1, 19,-1,23,-1,  23,-1,26,-1, 24,-1,28,-1
        },
        {
            24,28,31,36, 24,28,31,36,  21,24,28,33, 21,24,28,33,
            19,23,26,31, 19,23,26,31,  24,28,31,36, 24,28,31,36,
            21,24,28,33, 21,24,28,33,  17,21,24,29, 17,21,24,29,
            19,23,26,31, 19,23,26,31,  19,23,26,31, 24,28,31,36
        },
        {
            12,-1,24,-1, 12,-1,24,-1,   9,-1,21,-1,  9,-1,21,-1,
             7,-1,19,-1,  7,-1,19,-1,  12,-1,24,-1, 12,-1,24,11,
             9,-1,21,-1,  9,-1,21,-1,   5,-1,17,-1,  5,-1,17,-1,
             7,-1,19,-1,  7,-1,19,-1,   7,11,14,19, 12,-1,24,-1
        },
        {
            1,0,2,0, 5,0,2,0, 1,0,2,0, 5,0,2,2,
            1,0,2,0, 5,0,2,0, 1,0,2,0, 5,2,2,8,
            1,0,2,0, 5,0,2,0, 1,0,2,0, 5,0,2,2,
            1,0,2,0, 5,0,2,0, 1,2,6,2, 5,2,4,2
        }
    },

    /* 7: BGM_TRACK_VOLCANO_BRAWL — Intense Fast Arena Battle (~158 BPM, D minor) */
    {
        2093, 40, 96, 32, 8, 1020, 440, 520, 1380, 228, 240, 206, 234, 0x02C00000u,
        {
            38,-1,38,41, 45,-1,44,41,  43,-1,41,38, 37,-1,38,41,
            38,-1,41,45, 46,-1,45,41,  43,-1,41,40, 38,-1,37,-1,
            45,-2,43,41, 40,-1,41,43,  45,-1,46,45, 43,-1,41,-1,
            38,-1,41,43, 45,-1,43,41,  40,-1,38,37, 38,-1,45,-1
        },
        {
            14,-2,14,-2, 17,-2,17,-2,  19,-2,19,-2, 13,-2,13,-2,
            14,-2,14,-2, 22,-2,22,-2,  19,-2,19,-2, 21,-2,21,-2,
            26,-2,26,-2, 21,-2,21,-2,  22,-2,22,-2, 19,-2,19,-2,
            14,-2,14,-2, 22,-2,22,-2,  21,-2,21,-2, 26,-2,26,-1
        },
        {
            14,17,21,26, 21,26,29,26,  19,22,26,31, 13,16,21,25,
            14,17,21,26, 22,26,29,34,  19,22,26,31,  9,13,16,21,
            14,17,21,26, 17,21,24,29,  10,14,17,22, 19,22,26,31,
            14,17,21,26, 10,14,17,22,   9,13,16,21, 14,17,21,26
        },
        {
             2, 2,14, 2,  2,14, 2,14,   7, 7,19, 7,  9, 9,21, 9,
             2, 2,14, 2, 10,10,22,10,   7, 7,19, 7,  9,13,16,21,
             2, 2,14, 2,  5, 5,17, 5,  10,10,22,10,  7, 7,19, 7,
             2, 2,14, 2, 10,10,22,10,   9, 9,21, 9,  2,14, 2,14
        },
        {
            1,2,1,2, 5,2,1,2, 1,2,1,2, 5,2,6,2,
            1,2,1,2, 5,2,1,8, 1,2,1,2, 5,4,6,2,
            1,2,1,2, 5,2,2,1, 1,2,1,2, 5,2,6,2,
            1,2,1,2, 5,2,1,8, 1,1,6,6, 5,4,10,4
        }
    },

    /* 8: BGM_TRACK_CRYSTAL_STAR — Sparkling Frantic Rush & Race (~142 BPM, G major) */
    {
        2329, 112, 128, 32, 7, 940, 420, 500, 1280, 234, 242, 210, 234, 0x02600000u,
        {
            31,-1,35,38, 43,-1,42,38,  40,-1,38,35, 36,-1,38,-1,
            43,-1,42,40, 38,-1,35,31,  33,-1,35,38, 42,-1,38,-1,
            47,-1,43,40, 45,-1,42,38,  43,-1,40,36, 42,-1,38,-1,
            36,-1,40,43, 38,-1,42,45,  47,-1,45,42, 43,-1,-1,-1
        },
        {
            19,-2,-2,-2, -2,-2,-2,-2,  24,-2,-2,-2, 26,-2,-2,-2,
            23,-2,-2,-2, -2,-2,-2,-2,  21,-2,-2,-2, 26,-2,-2,-2,
            28,-2,-2,-2, 26,-2,-2,-2,  24,-2,-2,-2, 26,-2,-2,-2,
            24,-2,-2,-2, 26,-2,-2,-2,  23,-2,26,-2, 31,-2,-2,-1
        },
        {
            19,23,26,31, 23,26,31,35,  12,16,19,24, 14,18,21,26,
            19,23,26,31, 23,26,31,35,  21,24,28,33, 14,18,21,26,
            16,19,23,28, 14,18,21,26,  12,16,19,24, 14,18,21,26,
            12,16,19,24, 14,18,21,26,  19,23,26,31, 26,31,35,43
        },
        {
             7,-1,19,-1,  7,-1,19,14,   0,-1,12,-1,  2,-1,14,-1,
             7,-1,19,-1, 11,-1,23,-1,   9,-1,21,-1,  2,-1,14,-1,
             4,-1,16,-1,  2,-1,14,-1,   0,-1,12,-1,  2,-1,14,-1,
             0,-1,12, 0,  2,-1,14, 2,   7,-1,14,-1,  7,11,14,19
        },
        {
            1,2,2,2, 5,2,2,0, 1,2,2,2, 5,2,2,8,
            1,2,2,2, 5,2,2,0, 1,2,2,2, 5,2,6,2,
            1,2,2,2, 5,2,2,2, 1,2,2,2, 5,2,2,2,
            1,2,2,2, 5,2,2,8, 1,2,6,2, 5,2,4,10
        }
    },

    /* 9: BGM_TRACK_VICTORY — Triumphant Podium Fanfare Loop (~134 BPM, C/F/G major) */
    {
        2468, 96, 128, 48, 8, 980, 460, 460, 1300, 238, 246, 214, 240, 0x02600000u,
        {
            36,-1,36,38, 40,-1,43,-1,  41,-1,40,38, 40,-1,36,-1,
            33,-1,36,-1, 38,-1,41,-1,  40,43,40,38, 36,-2,-1,-1,
            40,-1,43,-1, 45,-1,43,-1,  41,-1,45,43, 40,-1,36,-1,
            41,-1,38,-1, 43,-1,45,-1,  47,-1,43,45, 36,-2,-1,-1
        },
        {
            24,-2,-2,-2, -2,-2,-2,-2,  17,-2,-2,-2, 19,-2,-2,-2,
            21,-2,-2,-2, 17,-2,-2,-2,  19,-2,-2,-2, 24,-2,-2,-1,
            28,-2,-2,-2, 21,-2,-2,-2,  29,-2,-2,-2, 28,-2,-2,-2,
            26,-2,-2,-2, 23,-2,-2,-2,  23,-2,26,-2, 28,-2,-2,-1
        },
        {
            24,28,31,36, 24,28,31,36,  17,21,24,29, 19,23,26,31,
            21,24,28,33, 17,21,24,29,  19,23,26,31, 24,28,31,36,
            24,28,31,36, 21,24,28,33,  17,21,24,29, 24,28,31,36,
            14,17,21,26, 19,23,26,31,  19,23,26,31, 24,28,31,36
        },
        {
            12,-1,24,-1, 12,-1,19,-1,   5,-1,17,-1,  7,-1,19,-1,
             9,-1,21,-1,  5,-1,17,-1,   7,-1,19,-1, 12,-1,19,-1,
            12,-1,24,-1,  9,-1,21,-1,   5,-1,17,-1, 12,-1,19,-1,
             2,-1,14,-1,  7,-1,19,-1,   7,11,14,19, 12,-1,24,-1
        },
        {
            1,0,2,0, 5,0,2,2, 1,0,2,0, 5,0,2,0,
            1,0,2,0, 5,0,2,2, 1,2,5,0, 1,0,2,0,
            1,0,2,0, 5,0,2,2, 1,0,2,0, 5,0,2,0,
            1,0,2,0, 5,0,2,2, 1,2,6,2, 5,0,1,0
        }
    }
};

static void bgm_reset(bgm_track_id_t track) {
    memset(&g_bgm, 0, sizeof(g_bgm));
    g_bgm.track = (track >= 0 && track < BGM_TRACK_COUNT) ? track : BGM_TRACK_MENU;
    g_bgm.lfsr = 0xACE1u;
}

static void bgm_trigger_step(void) {
    const bgm_track_def_t *td = &BGM_TRACKS[g_bgm.track];
    int s = g_bgm.step;
    int8_t n_lead = td->lead[s];
    int8_t n_harm = td->harm[s];
    int8_t n_arp  = td->arp[s];
    int8_t n_bass = td->bass[s];
    uint8_t drm   = td->drums[s];

    /* Subtle musical variation on odd loops (harmony + octave lift on B-section) */
    if ((g_bgm.loop_count & 1u) != 0u && s >= 32 && n_lead >= 0 && n_lead <= 35) {
        n_lead = (int8_t)(n_lead + 12);
    }

    if (n_lead == BGM_REST) {
        g_bgm.lead_env = (g_bgm.lead_env * 64) >> 8;
    } else if (n_lead >= 0 && n_lead < 48) {
        g_bgm.lead_inc = BGM_NOTE_INC_Q32[n_lead];
        g_bgm.lead_env = td->lead_peak;
    }

    if (n_harm == BGM_REST) {
        g_bgm.harm_env = (g_bgm.harm_env * 96) >> 8;
    } else if (n_harm >= 0 && n_harm < 48) {
        g_bgm.harm_inc = BGM_NOTE_INC_Q32[n_harm];
        g_bgm.harm_env = td->harm_peak;
    }

    if (n_arp >= 0 && n_arp < 48) {
        int a_note = n_arp;
        if ((g_bgm.loop_count & 1u) != 0u && (s & 3) == 3 && a_note <= 35) {
            a_note += 12;
        }
        g_bgm.arp_inc = BGM_NOTE_INC_Q32[a_note];
        g_bgm.arp_env = td->arp_peak;
    }

    if (n_bass >= 0 && n_bass < 48) {
        g_bgm.bass_inc = BGM_NOTE_INC_Q32[n_bass];
        g_bgm.bass_env = td->bass_peak;
    }

    if (drm & 1u) {
        g_bgm.kick_ph = 0u;
        g_bgm.kick_inc = td->kick_start_inc;
        g_bgm.kick_env = 1280;
    } else if (drm & 8u) {
        /* Accent tom fill */
        g_bgm.kick_ph = 0u;
        g_bgm.kick_inc = 0x04800000u;
        g_bgm.kick_env = 900;
    }
    if (drm & 2u) {
        g_bgm.hat_env = 460;
    }
    if (drm & 4u) {
        g_bgm.snare_env = 920;
    }

    g_bgm.step = s + 1;
    if (g_bgm.step >= BGM_LEN) {
        g_bgm.step = 0;
        g_bgm.loop_count++;
    }
    g_bgm.step_samples_rem = td->step_samples;
}

static int32_t bgm_render_sample(void) {
    const bgm_track_def_t *td = &BGM_TRACKS[g_bgm.track];
    int32_t out = 0;
    uint32_t t;
    uint32_t l_inc;

    if (g_bgm.step_samples_rem <= 0) {
        bgm_trigger_step();
    }
    --g_bgm.step_samples_rem;

    /* Update envelopes, vibrato LFO, and kick pitch sweep every 64 samples (pure integer) */
    if (++g_bgm.env_div >= 64) {
        g_bgm.env_div = 0;
        g_bgm.vib_phase = (g_bgm.vib_phase + 1u) & 31u;

        g_bgm.lead_env  = (g_bgm.lead_env  * td->lead_dec) >> 8;
        g_bgm.harm_env  = (g_bgm.harm_env  * td->harm_dec) >> 8;
        g_bgm.arp_env   = (g_bgm.arp_env   * td->arp_dec)  >> 8;
        g_bgm.bass_env  = (g_bgm.bass_env  * td->bass_dec) >> 8;
        g_bgm.kick_env  = (g_bgm.kick_env  * 192) >> 8;
        g_bgm.kick_inc -= g_bgm.kick_inc >> 4;
        g_bgm.snare_env = (g_bgm.snare_env * 168) >> 8;
        g_bgm.hat_env   = (g_bgm.hat_env   * 152) >> 8;

        if (g_bgm.hat_env > 6 || g_bgm.snare_env > 6) {
            uint32_t bit = ((g_bgm.lfsr >> 0) ^ (g_bgm.lfsr >> 2) ^
                            (g_bgm.lfsr >> 3) ^ (g_bgm.lfsr >> 5)) & 1u;
            g_bgm.lfsr = (g_bgm.lfsr >> 1) | (bit << 15);
            g_bgm.noise_hold = (g_bgm.lfsr & 1u) ? 1 : -1;
        }
    }

    /* Ch 1: PWM Lead with subtle triangle vibrato */
    if (g_bgm.lead_env > 4) {
        uint32_t vp = g_bgm.vib_phase;
        int32_t vtri = (vp < 16u) ? ((int32_t)vp - 8) : (24 - (int32_t)vp);
        int32_t delta = (int32_t)(g_bgm.lead_inc >> td->vib_shift) * vtri / 8;
        l_inc = (uint32_t)((int32_t)g_bgm.lead_inc + delta);
        g_bgm.lead_ph += l_inc;
        out += ((g_bgm.lead_ph >> 24) < td->lead_duty) ? g_bgm.lead_env : -g_bgm.lead_env;
    }

    /* Ch 2: Warm Harmony / Pad pulse */
    if (g_bgm.harm_env > 4) {
        g_bgm.harm_ph += g_bgm.harm_inc;
        out += ((g_bgm.harm_ph >> 24) < td->harm_duty) ? g_bgm.harm_env : -g_bgm.harm_env;
    }

    /* Ch 3: Crisp Chiptune Arpeggio */
    if (g_bgm.arp_env > 4) {
        g_bgm.arp_ph += g_bgm.arp_inc;
        out += ((g_bgm.arp_ph >> 24) < td->arp_duty) ? g_bgm.arp_env : -g_bgm.arp_env;
    }

    /* Ch 4: Smooth Triangle Bass */
    if (g_bgm.bass_env > 4) {
        int32_t tri;
        g_bgm.bass_ph += g_bgm.bass_inc;
        t = g_bgm.bass_ph >> 24;
        tri = (t < 128u) ? ((int32_t)(t * 2u) - 128) : (383 - (int32_t)(t * 2u));
        out += (tri * g_bgm.bass_env) >> 7;
    }

    /* Ch 5: Punchy Triangle Kick / Tom */
    if (g_bgm.kick_env > 6) {
        int32_t ktri;
        g_bgm.kick_ph += g_bgm.kick_inc;
        t = g_bgm.kick_ph >> 24;
        ktri = (t < 128u) ? ((int32_t)(t * 2u) - 128) : (383 - (int32_t)(t * 2u));
        out += (ktri * g_bgm.kick_env) >> 7;
    }

    /* Ch 6: Snare (thump + LFSR burst) & crisp Hi-Hat */
    if (g_bgm.snare_env > 6 || g_bgm.hat_env > 6) {
        uint32_t bit = ((g_bgm.lfsr >> 0) ^ (g_bgm.lfsr >> 2) ^
                        (g_bgm.lfsr >> 3) ^ (g_bgm.lfsr >> 5)) & 1u;
        int32_t n = (g_bgm.lfsr & 1u) ? 1 : -1;
        g_bgm.lfsr = (g_bgm.lfsr >> 1) | (bit << 15);
        if (g_bgm.snare_env > 6) {
            out += n * g_bgm.snare_env + g_bgm.noise_hold * (g_bgm.snare_env >> 1);
        }
        if (g_bgm.hat_env > 6) {
            out += n * g_bgm.hat_env;
        }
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

    /* Route 10 chiptune tracks via pitch bands on natural flow SFX (zero core header changes) */
    if (id == SFX_COUNTDOWN_GO && pitch >= 0.95f && pitch <= 1.05f) {
        bgm_track_id_t target = (pitch < 0.97f) ? BGM_TRACK_VOLCANO_BRAWL
                              : (pitch < 0.99f) ? BGM_TRACK_RABBIDS_FUNK
                              : (pitch <= 1.01f) ? BGM_TRACK_CYBER_ACTION
                              : (pitch < 1.03f) ? BGM_TRACK_DISCO_FEVER
                                                : BGM_TRACK_CRYSTAL_STAR;
        bgm_reset(target);
    } else if (id == SFX_WIN_FANFARE) {
        bgm_reset(BGM_TRACK_VICTORY);
    } else if (id == SFX_MENU_CONFIRM) {
        if (pitch >= 0.92f && pitch < 0.95f) {
            if (g_bgm.track != BGM_TRACK_BOARD_VOLCANO) bgm_reset(BGM_TRACK_BOARD_VOLCANO);
        } else if (pitch >= 0.96f && pitch < 0.985f) {
            if (g_bgm.track != BGM_TRACK_BOARD_TROPICAL) bgm_reset(BGM_TRACK_BOARD_TROPICAL);
        } else if (pitch >= 0.99f && pitch <= 1.015f) {
            if (g_bgm.track != BGM_TRACK_MENU) bgm_reset(BGM_TRACK_MENU);
        } else if (pitch >= 1.02f && pitch <= 1.045f) {
            if (g_bgm.track != BGM_TRACK_BOARD_COSMIC) bgm_reset(BGM_TRACK_BOARD_COSMIC);
        }
    }

    /* Silent BGM cue: don't consume an SFX voice slot */
    if (volume <= 0.001f) {
        return;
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

/* Pure integer Q16.16/Q8 audio mixer + 6-channel chiptune renderer (zero float ops, zero malloc) */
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
