#include "core/audio_synth.h"
#include "core/math3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DCG_ACTIVE_SFX_CAP   4
#define DCG_SFX_COOLDOWN_SMP 1320  /* ~60 ms anti-spam gate for 8-player chaos */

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

typedef enum bgm_bass_mode_t {
    BASS_SUB_FUNK = 0,  /* Punchy sine+square octave electro-funk (French House / Big Beat) */
    BASS_ACID_303,      /* Squelchy resonant TB-303 sawtooth (Acid Techno / Industrial) */
    BASS_REESE_DNB      /* Dual detuned dark sawtooth Reese (WipEout Drum & Bass / Trance) */
} bgm_bass_mode_t;

typedef enum bgm_lead_mode_t {
    LEAD_FM_PLUCK = 0,  /* 2-op metallic cyber FM pluck (WipEout 3 / Cyberpunk 2077) */
    LEAD_SUPERSAW,      /* Dual detuned 2000s trance/house supersaw */
    LEAD_HOOVER_STAB    /* Wide PWM rave/big-beat stab */
} bgm_lead_mode_t;

typedef struct bgm_state_t {
    bgm_track_id_t track;
    int            step;
    int32_t        step_samples_rem;
    int32_t        env_div;
    uint32_t       loop_count;
    uint32_t       lfo_phase;

    /* Ch 1: Signature Electro Lead (detuned supersaw / 2-op FM / hoover PWM) */
    uint32_t       lead_ph;
    uint32_t       lead_ph2;
    uint32_t       lead_inc;
    int32_t        lead_env;
    int32_t        lead_lp;
    int32_t        lead_cut;

    /* Ch 2: Sparse High-Tech Arpeggio / Rim Accent */
    uint32_t       arp_ph;
    uint32_t       arp_inc;
    int32_t        arp_env;

    /* Ch 3: Electro Bass (303 Acid / Reese DnB / Sub-Funk) + resonant 1-pole LPF */
    uint32_t       bass_ph;
    uint32_t       bass_ph2;
    uint32_t       bass_inc;
    int32_t        bass_env;
    int32_t        bass_lp;
    int32_t        bass_bp;
    int32_t        bass_cut;

    /* Ch 4: 909 Sine Pitch-Drop Kick + Sidechain Envelope + HPF Clap/Hat */
    uint32_t       kick_ph;
    uint32_t       kick_inc;
    int32_t        kick_env;
    int32_t        sidechain;   /* 0..256 duck depth driven by kick */
    int32_t        snare_env;
    int32_t        hat_env;
    uint32_t       lfsr;
    int32_t        prev_noise;
} bgm_state_t;

static synth_sfx_t   g_sfx[SFX_COUNT];
static synth_voice_t g_voices[DCG_AUDIO_MAX_VOICES];
static int32_t       g_sfx_cooldown[SFX_COUNT];
static bgm_state_t   g_bgm;
static int16_t       g_sin_lut[256]; /* -256..+256 precomputed once at init */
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
    int32_t         step_samples; /* 16th-note length at 22050 Hz */
    bgm_bass_mode_t bass_mode;
    bgm_lead_mode_t lead_mode;
    uint8_t         sidechain_depth; /* 0..160: how deeply kick pumps synth bus */
    uint8_t         bass_res;        /* 0..160: TB-303 filter resonance feedback */
    int16_t         lead_peak;
    int16_t         arp_peak;
    int16_t         bass_peak;
    int16_t         kick_peak;
    int16_t         lead_dec;        /* /256 every 64 samples */
    int16_t         arp_dec;
    int16_t         bass_dec;
    uint32_t        kick_start_inc;
    int8_t          lead[BGM_LEN];
    int8_t          arp[BGM_LEN];
    int8_t          bass[BGM_LEN];
    /* bit 0 = 909 kick, bit 1 = closed hat, bit 2 = snare/clap, bit 3 = open hat / rim */
    uint8_t         drums[BGM_LEN];
} bgm_track_def_t;

/* 10 Distinct 2000s Electro / WipEout / Acid Techno / DnB / French House Tracks
 * Note index: 0=C2, 12=C3, 24=C4, 36=C5, 47=B5 ; -1=REST, -2=HOLD */
static const bgm_track_def_t BGM_TRACKS[BGM_TRACK_COUNT] = {
    /* 0: BGM_TRACK_MENU — WipEout 3 Minimal Electro Lounge (122 BPM, A minor) */
    {
        2711, BASS_SUB_FUNK, LEAD_FM_PLUCK, 110, 48,
        3600, 1450, 4400, 4600, 232, 206, 238, 0x02400000u,
        {
            33,-1,-1,36, -1,-1,40,-1,  38,-1,36,-1, 33,-2,-1,-1,
            31,-1,-1,33, -1,-1,36,-1,  35,-1,33,-1, 28,-2,-1,-1,
            45,-1,-1,43, -1,-1,40,-1,  38,-1,40,43, 40,-2,-1,-1,
            36,-1,38,-1, 40,-1,36,-1,  33,-1,31,-1, 33,-2,-1,-1
        },
        {
            -1,-1,33,-1, -1,-1,36,-1,  -1,-1,40,-1, -1,-1,33,-1,
            -1,-1,31,-1, -1,-1,35,-1,  -1,-1,38,-1, -1,-1,31,-1,
            -1,-1,45,-1, -1,-1,40,-1,  -1,-1,38,-1, -1,-1,40,-1,
            -1,-1,36,-1, -1,-1,38,-1,  -1,-1,33,-1, -1,36,40,-1
        },
        {
             9,-1,-1, 9, -1, 9,12,-1,   9,-1,16,-1, 14,-1,12,-1,
             7,-1,-1, 7, -1, 7,11,-1,   7,-1,14,-1, 12,-1,11,-1,
             5,-1,-1, 5, -1, 5, 9,-1,   5,-1,12,-1,  7,-1,14,-1,
             9,-1,-1, 9,  7,-1, 5,-1,   4,-1, 7,-1,  9,-1,-1,-1
        },
        {
            1,0,2,0, 5,0,2,8, 1,0,2,1, 5,0,2,0,
            1,0,2,0, 5,0,2,8, 1,0,2,0, 5,2,10,4,
            1,0,2,0, 5,0,2,8, 1,0,2,1, 5,0,2,0,
            1,0,2,0, 5,0,8,0, 1,0,2,1, 5,0,10,2
        }
    },

    /* 1: BGM_TRACK_BOARD_TROPICAL (NEO-PALM BAY) — 2000s French Filter House (126 BPM, F minor) */
    {
        2625, BASS_SUB_FUNK, LEAD_SUPERSAW, 145, 72,
        3500, 1300, 4600, 5000, 236, 200, 234, 0x02600000u,
        {
            29,-1,-1,32, -1,-1,36,-1,  34,-1,32,-1, 36,-2,-1,-1,
            39,-1,-1,36, -1,-1,34,-1,  32,-1,29,-1, 32,-2,-1,-1,
            41,-1,-1,39, -1,36,39,-1,  41,-1,44,-1, 41,-2,-1,-1,
            39,-1,36,-1, 34,-1,32,-1,  36,-1,34,-1, 29,-2,-1,-1
        },
        {
            -1,29,-1,32, -1,36,-1,32,  -1,34,-1,36, -1,39,-1,36,
            -1,32,-1,36, -1,39,-1,36,  -1,29,-1,32, -1,34,-1,32,
            -1,41,-1,39, -1,36,-1,39,  -1,41,-1,44, -1,41,-1,36,
            -1,39,-1,36, -1,34,-1,32,  -1,36,-1,32, -1,29,-1,-1
        },
        {
             5,-1,17,-1,  5,-1,17, 8,  10,-1,22,-1, 10,-1,22,12,
             8,-1,20,-1,  8,-1,20,10,   5,-1,17,-1, 12,-1,15,-1,
             5,-1,17,-1,  8,-1,20,-1,  10,-1,22,-1, 12,-1,24,-1,
             8,-1,20,-1, 10,-1,22,-1,  12,-1,17,-1,  5,-1,17,-1
        },
        {
            1,0,8,0, 5,0,8,0, 1,0,8,0, 5,0,8,2,
            1,0,8,0, 5,0,8,0, 1,0,8,0, 5,2,8,4,
            1,0,8,0, 5,0,8,0, 1,0,8,0, 5,0,8,2,
            1,0,8,0, 5,0,8,0, 1,2,8,2, 5,4,8,10
        }
    },

    /* 2: BGM_TRACK_BOARD_VOLCANO (FORGE REACTOR) — Industrial Breakbeat Acid (132 BPM, D minor) */
    {
        2506, BASS_ACID_303, LEAD_HOOVER_STAB, 120, 148,
        3550, 1250, 4800, 5200, 234, 196, 236, 0x02A00000u,
        {
            26,-2,-1,29, -1,-1,33,-1,  32,-1,29,-1, 26,-1,-1,-1,
            26,-1,29,-1, 34,-2,-1,-1,  33,-1,31,-1, 29,-2,-1,-1,
            38,-2,-1,36, 34,-1,33,-1,  34,-1,38,-1, 37,-2,-1,-1,
            38,-1,33,-1, 31,-1,29,-1,  26,-2,28,-1, 29,-1,-1,-1
        },
        {
            -1,-1,26,-1, -1,-1,-1,29,  -1,-1,33,-1, -1,-1,26,-1,
            -1,-1,26,-1, -1,-1,34,-1,  -1,-1,33,-1, -1,31,29,-1,
            -1,-1,38,-1, -1,-1,34,-1,  -1,-1,38,-1, -1,-1,37,-1,
            -1,-1,38,-1, -1,-1,31,-1,  -1,26,-1,29, -1,-1,33,-1
        },
        {
             2, 2,14,-1,  2,-1,14, 5,   2, 2,14,-1,  3,-1,15,-1,
             2, 2,14,-1, 10,-1,22,-1,   7,-1,19,-1,  9,-1,21, 9,
             2,14, 2,14,  5,17, 5,17,  10,22,10,22,  9,21,13,21,
             2,-1,14, 2,  7,-1,19, 7,   2, 2, 5, 7,  9,-1,21,-1
        },
        {
            1,0,2,1, 5,0,2,8, 0,1,2,0, 5,0,2,2,
            1,0,2,1, 5,0,8,0, 1,0,2,1, 5,2,6,10,
            1,0,2,1, 5,0,2,8, 0,1,2,1, 5,0,6,2,
            1,0,2,1, 5,0,8,0, 1,2,5,2, 1,4,6,10
        }
    },

    /* 3: BGM_TRACK_BOARD_COSMIC (ORBITAL GRID) — Deep Cyber Progressive Trance (136 BPM, E minor) */
    {
        2432, BASS_REESE_DNB, LEAD_FM_PLUCK, 128, 92,
        3600, 1600, 4500, 4900, 240, 214, 242, 0x02500000u,
        {
            40,-2,-1,-1, 35,-2,-1,31,  35,-1,38,-1, 40,-2,-1,-1,
            36,-2,-1,-1, 31,-2,-1,28,  31,-1,35,-1, 33,-2,-1,-1,
            40,-1,43,-1, 47,-2,-1,45,  43,-1,42,-1, 43,-2,-1,-1,
            40,-1,38,-1, 35,-2,-1,31,  33,-1,35,-1, 39,-2,-1,-1
        },
        {
            28,-1,31,-1, 35,-1,40,-1,  28,-1,31,-1, 35,-1,38,-1,
            24,-1,28,-1, 31,-1,36,-1,  26,-1,31,-1, 35,-1,38,-1,
            28,-1,31,-1, 35,-1,40,-1,  26,-1,30,-1, 33,-1,38,-1,
            24,-1,28,-1, 31,-1,36,-1,  23,-1,27,-1, 30,-1,35,-1
        },
        {
             4,16,16, 4, 16, 4,16,16,   4,16,16, 4, 16, 4,19,16,
             0,12,12, 0, 12, 0,12,12,   2,14,14, 2, 14, 2,14,14,
             4,16,16, 4, 16, 4,19,16,   2,14,14, 2, 14, 2,18,14,
             0,12,12, 0,  2,14,14, 2,   0,12,12, 0, 11,-1,23,-1
        },
        {
            1,2,8,2, 5,2,8,2, 1,2,8,2, 5,2,8,2,
            1,2,8,2, 5,2,8,2, 1,2,8,2, 5,2,8,4,
            1,2,8,2, 5,2,8,2, 1,2,8,2, 5,2,8,2,
            1,2,8,2, 5,2,8,2, 1,2,8,2, 5,4,8,10
        }
    },

    /* 4: BGM_TRACK_CYBER_ACTION — WipEout 2097 Drum & Bass / Jungle (164 BPM, G minor) */
    {
        2017, BASS_REESE_DNB, LEAD_FM_PLUCK, 115, 110,
        3750, 1550, 5000, 5400, 224, 198, 246, 0x02C00000u,
        {
            31,-1,-1,34, -1,-1,38,-1,  37,-1,34,-1, 31,-1,-1,-1,
            34,-1,-1,38, -1,-1,43,-1,  41,-1,38,-1, 36,-1,-1,-1,
            43,-1,-1,41, 38,-1,34,-1,  36,-1,38,-1, 41,-1,-1,-1,
            43,-1,41,-1, 38,-1,37,-1,  34,-1,31,-1, 38,-2,-1,-1
        },
        {
            -1,31,-1,-1, -1,34,-1,-1,  -1,38,-1,-1, -1,34,-1,31,
            -1,34,-1,-1, -1,38,-1,-1,  -1,43,-1,-1, -1,41,-1,38,
            -1,43,-1,41, -1,38,-1,34,  -1,36,-1,38, -1,41,-1,38,
            -1,43,-1,38, -1,34,-1,31,  -1,34,-1,38, -1,43,-1,-1
        },
        {
             7,-2,-2,-2, -2,-2,-1, 7,  10,-2,-2,-2, -2,-2,12,-1,
             3,-2,-2,-2, -2,-2,-1, 3,   5,-2,-2,-2, -2,-2, 7,-1,
             7,-2,-2,-2, 10,-2,-2,-2,   8,-2,-2,-2,  5,-2,-2,-1,
             3,-2,-2,-1,  5,-2,-2,-1,   7,-1,10,-1, 14,-2,-1,-1
        },
        {
            /* Iconic fast DnB / Jungle 2-step breakbeat: K...S..K..K.S... */
            1,0,2,0, 4,2,8,1, 2,0,1,2, 4,0,2,8,
            1,0,2,0, 4,2,8,1, 2,1,0,2, 4,2,6,8,
            1,0,2,0, 4,2,8,1, 2,0,1,2, 4,0,2,8,
            1,0,2,1, 4,2,8,0, 1,2,4,2, 1,4,6,10
        }
    },

    /* 5: BGM_TRACK_RABBIDS_FUNK — 2000s Big Beat / Chemical Bros Funk (128 BPM, C minor) */
    {
        2584, BASS_SUB_FUNK, LEAD_HOOVER_STAB, 130, 118,
        3650, 1400, 4800, 5200, 228, 198, 232, 0x02800000u,
        {
            36,-1,39,-1, 42,-1,39,36,  34,-1,36,-1, -1,-1,31,-1,
            36,-1,39,41, 43,-1,41,39,  36,-1,34,-1, 31,-1,-1,-1,
            48,-1,-1,46, 43,-1,41,39,  41,-1,43,-1, 46,-1,-1,-1,
            43,-1,41,-1, 39,-1,36,-1,  34,-1,31,-1, 36,-2,-1,-1
        },
        {
            -1,-1,36,-1, -1,39,-1,-1,  -1,-1,34,-1, -1,31,-1,-1,
            -1,-1,36,-1, -1,43,-1,-1,  -1,-1,39,-1, -1,34,-1,-1,
            -1,48,-1,46, -1,43,-1,39,  -1,41,-1,43, -1,46,-1,-1,
            -1,43,-1,39, -1,36,-1,34,  -1,31,-1,34, -1,36,-1,-1
        },
        {
            12,-1,12,15, -1,17,18,17,  12,-1,15,-1, 10,-1, 7,-1,
            12,-1,12,15, -1,19,17,15,  10,-1,12,-1,  7,-1,10,-1,
             5,-1,17,-1,  8,-1,20,-1,  10,-1,22,-1,  7,-1,19,-1,
            12,-1,15,-1, 17,-1,19,-1,  10,-1, 7,-1, 12,-1,24,-1
        },
        {
            /* Heavy Big Beat breakbeat groove */
            1,0,2,0, 5,0,2,1, 0,2,1,0, 5,0,2,8,
            1,0,2,1, 5,0,8,0, 1,2,1,0, 5,2,6,8,
            1,0,2,0, 5,0,2,1, 0,2,1,0, 5,0,8,2,
            1,0,2,1, 5,0,8,1, 0,2,5,2, 1,4,6,10
        }
    },

    /* 6: BGM_TRACK_DISCO_FEVER — EXACT 125.0 BPM Daft-Punk French Electro-Disco (2646 smp/step!) */
    {
        2646, BASS_SUB_FUNK, LEAD_SUPERSAW, 155, 84,
        3650, 1450, 4700, 5300, 236, 202, 234, 0x02700000u,
        {
            38,-1,42,-1, 45,-2,42,38,  35,-1,38,-1, 42,-2,38,-1,
            33,-1,37,-1, 40,-2,37,33,  38,-1,40,-1, 42,-2,-1,-1,
            45,-1,47,-1, 45,42,38,-1,  43,-1,45,-1, 43,40,35,-1,
            42,-1,45,-1, 47,-2,45,42,  40,-1,37,-1, 38,-2,-1,-1
        },
        {
            -1,38,-1,42, -1,45,-1,42,  -1,35,-1,38, -1,42,-1,38,
            -1,33,-1,37, -1,40,-1,37,  -1,38,-1,40, -1,42,-1,45,
            -1,45,-1,42, -1,38,-1,42,  -1,43,-1,40, -1,35,-1,40,
            -1,42,-1,45, -1,47,-1,45,  -1,40,-1,37, -1,38,-1,-1
        },
        {
            14,-1,26,-1, 14,-1,26,18,  11,-1,23,-1, 11,-1,23,14,
             9,-1,21,-1,  9,-1,21,13,  14,-1,26,-1, 14,16,18,21,
             7,-1,19,-1,  7,-1,19,11,   9,-1,21,-1,  9,-1,21,13,
            11,-1,23,-1, 14,-1,26,-1,   9,-1,21,-1, 14,-1,26,-1
        },
        {
            1,0,8,0, 5,0,8,0, 1,0,8,0, 5,0,8,2,
            1,0,8,0, 5,0,8,0, 1,0,8,0, 5,2,8,4,
            1,0,8,0, 5,0,8,0, 1,0,8,0, 5,0,8,2,
            1,0,8,0, 5,0,8,0, 1,2,8,2, 5,4,8,10
        }
    },

    /* 7: BGM_TRACK_VOLCANO_BRAWL — Hard Acid Techno / Cyberpunk Combat (144 BPM, F# minor) */
    {
        2297, BASS_ACID_303, LEAD_HOOVER_STAB, 145, 160,
        3800, 1350, 5100, 5600, 230, 194, 232, 0x02F00000u,
        {
            30,-1,-1,30, 33,-1,37,-1,  36,-1,33,-1, 30,-1,-1,-1,
            30,-1,33,-1, 37,-1,42,-1,  40,-1,37,-1, 33,-1,-1,-1,
            42,-1,-1,40, 37,-1,36,-1,  37,-1,42,-1, 45,-1,-1,-1,
            42,-1,40,-1, 37,-1,33,-1,  30,-1,33,-1, 37,-2,-1,-1
        },
        {
            -1,-1,30,-1, -1,-1,37,-1,  -1,-1,33,-1, -1,-1,30,-1,
            -1,-1,30,-1, -1,-1,42,-1,  -1,-1,37,-1, -1,-1,33,-1,
            -1,42,-1,40, -1,37,-1,36,  -1,37,-1,42, -1,45,-1,-1,
            -1,42,-1,37, -1,33,-1,30,  -1,33,-1,37, -1,42,-1,-1
        },
        {
             6, 6,18, 6, 18, 6, 9,18,   6, 6,18, 6, 13, 6,18, 9,
             6, 6,18, 6, 11, 6,23,11,   9, 9,21, 9, 13, 9,18,13,
             6,18, 6,18,  9,21, 9,21,  11,23,11,23, 13,25,13,25,
             6,18, 6,18, 11,23, 9,21,   6, 6, 9,11, 13,18, 6,-1
        },
        {
            1,2,8,2, 5,2,8,2, 1,2,8,2, 5,2,8,1,
            1,2,8,2, 5,2,8,2, 1,2,8,2, 5,2,6,10,
            1,2,8,2, 5,2,8,2, 1,2,8,2, 5,2,8,1,
            1,2,8,2, 5,2,8,2, 1,1,5,2, 1,4,6,10
        }
    },

    /* 8: BGM_TRACK_CRYSTAL_STAR — Euphoric 2000s Euro-Trance / AG-Racer (140 BPM, A minor) */
    {
        2363, BASS_SUB_FUNK, LEAD_SUPERSAW, 150, 96,
        3850, 1650, 4700, 5200, 240, 210, 236, 0x02800000u,
        {
            33,-2,36,-1, 40,-2,45,-1,  43,-2,40,-1, 36,-2,-1,-1,
            41,-2,40,-1, 36,-2,33,-1,  36,-2,38,-1, 40,-2,-1,-1,
            45,-2,43,-1, 40,-2,43,-1,  45,-2,47,-1, 45,-2,43,-1,
            40,-2,38,-1, 36,-2,38,-1,  40,-2,43,-1, 45,-2,-1,-1
        },
        {
            33,36,40,45, 33,36,40,45,  33,36,40,45, 31,35,38,43,
            29,33,36,41, 29,33,36,41,  24,28,31,36, 31,35,38,43,
            33,36,40,45, 33,36,40,45,  29,33,36,41, 31,35,38,43,
            24,28,31,36, 31,35,38,43,  29,33,36,41, 31,35,38,43
        },
        {
             9,21,21, 9, 21, 9,21,21,   9,21,21, 9,  7,19,19, 7,
             5,17,17, 5, 17, 5,17,17,   0,12,12, 0,  7,19,19, 7,
             9,21,21, 9, 21, 9,21,21,   5,17,17, 5,  7,19,19, 7,
             0,12,12, 0,  7,19,19, 7,   5,17,17, 5,  7,19,21,19
        },
        {
            1,0,8,2, 5,0,8,2, 1,0,8,2, 5,0,8,2,
            1,0,8,2, 5,0,8,2, 1,0,8,2, 5,2,8,4,
            1,0,8,2, 5,0,8,2, 1,0,8,2, 5,0,8,2,
            1,0,8,2, 5,0,8,2, 1,2,8,2, 5,4,8,10
        }
    },

    /* 9: BGM_TRACK_VICTORY — Triumphant 2000s Electro Anthem (130 BPM, C major) */
    {
        2544, BASS_SUB_FUNK, LEAD_SUPERSAW, 135, 72,
        3900, 1550, 4500, 5000, 242, 212, 238, 0x02600000u,
        {
            36,-2,40,-1, 43,-2,40,-1,  45,-2,43,-1, 40,-2,-1,-1,
            38,-2,41,-1, 45,-2,43,-1,  40,-2,38,-1, 36,-2,-1,-1,
            43,-2,45,-1, 47,-2,45,-1,  43,-2,40,-1, 43,-2,-1,-1,
            45,-2,43,-1, 40,-2,38,-1,  36,-2,40,-1, 36,-2,-2,-1
        },
        {
            24,28,31,36, 24,28,31,36,  21,24,28,33, 24,28,31,36,
            26,29,33,38, 19,23,26,31,  24,28,31,36, 24,28,31,36,
            19,23,26,31, 19,23,26,31,  24,28,31,36, 24,28,31,36,
            29,33,36,41, 31,35,38,43,  24,28,31,36, 36,31,28,24
        },
        {
            12,-1,24,-1, 12,-1,24,16,   9,-1,21,-1, 12,-1,24,-1,
            14,-1,26,-1,  7,-1,19,-1,  12,-1,24,-1, 12,-1,16,-1,
             7,-1,19,-1,  7,-1,19,11,  12,-1,24,-1, 12,-1,19,-1,
             5,-1,17,-1,  7,-1,19,-1,  12,-1,24,-1, 12,-2,-1,-1
        },
        {
            1,0,8,0, 5,0,8,0, 1,0,8,0, 5,0,8,2,
            1,0,8,0, 5,0,8,0, 1,0,8,0, 5,2,8,4,
            1,0,8,0, 5,0,8,0, 1,0,8,0, 5,0,8,2,
            1,0,8,0, 5,0,8,0, 1,2,8,2, 5,4,8,10
        }
    }
};

static void bgm_reset(bgm_track_id_t track) {
    if (track < 0 || track >= BGM_TRACK_COUNT) track = BGM_TRACK_MENU;
    memset(&g_bgm, 0, sizeof(g_bgm));
    g_bgm.track = track;
    g_bgm.lfsr = 0xBEEFu;
}

static void bgm_trigger_step(void) {
    const bgm_track_def_t *td = &BGM_TRACKS[g_bgm.track];
    int s = g_bgm.step;
    int8_t n_lead = td->lead[s];
    int8_t n_arp  = td->arp[s];
    int8_t n_bass = td->bass[s];
    uint8_t drm   = td->drums[s];

    if (n_lead == BGM_REST) {
        g_bgm.lead_env = (g_bgm.lead_env * 3) >> 2;
    } else if (n_lead >= 0 && n_lead < 48) {
        int l_note = n_lead;
        /* Subtle 2nd-loop octave lift on final phrase */
        if ((g_bgm.loop_count & 1u) != 0u && s >= 48 && l_note <= 35) {
            l_note += 12;
        }
        g_bgm.lead_inc = BGM_NOTE_INC_Q32[l_note];
        g_bgm.lead_env = td->lead_peak;
        g_bgm.lead_cut = 216;
    }

    if (n_arp >= 0 && n_arp < 48) {
        int a_note = n_arp;
        if ((g_bgm.loop_count & 1u) != 0u && (s & 3) == 3 && a_note <= 35) {
            a_note += 12;
        }
        g_bgm.arp_inc = BGM_NOTE_INC_Q32[a_note];
        g_bgm.arp_env = td->arp_peak;
    }

    if (n_bass == BGM_REST) {
        g_bgm.bass_env = (g_bgm.bass_env * 3) >> 2;
    } else if (n_bass >= 0 && n_bass < 48) {
        g_bgm.bass_inc = BGM_NOTE_INC_Q32[n_bass];
        g_bgm.bass_env = td->bass_peak;
        /* Acid / electro filter envelope punch + slow 64-step LFO sweep */
        {
            int32_t sweep = (s < 32) ? (s * 2) : ((64 - s) * 2);
            int32_t cut = 148 + sweep;
            if (cut > 236) cut = 236;
            g_bgm.bass_cut = cut;
        }
    }

    if (drm & 1u) {
        g_bgm.kick_ph = 0u;
        g_bgm.kick_inc = td->kick_start_inc;
        g_bgm.kick_env = td->kick_peak;
        g_bgm.sidechain = (int32_t)td->sidechain_depth;
    }
    if (drm & 2u) {
        g_bgm.hat_env = 1350;
    } else if (drm & 8u) {
        /* Open 909 hi-hat accent */
        g_bgm.hat_env = 1950;
    }
    if (drm & 4u) {
        g_bgm.snare_env = 2750;
    }

    g_bgm.step = s + 1;
    if (g_bgm.step >= BGM_LEN) {
        g_bgm.step = 0;
        g_bgm.loop_count++;
    }
    g_bgm.step_samples_rem = td->step_samples;
}

/* Pure integer 2000s Electro synthesizer (zero floats, zero divisions) */
static int32_t bgm_render_sample(void) {
    const bgm_track_def_t *td = &BGM_TRACKS[g_bgm.track];
    int32_t synth_bus = 0;
    int32_t drum_bus  = 0;
    int32_t sc_gain;

    if (g_bgm.step_samples_rem <= 0) {
        bgm_trigger_step();
    }
    --g_bgm.step_samples_rem;

    /* Update envelopes, filter sweeps, sidechain recovery, and kick pitch drop every 64 samples */
    if (++g_bgm.env_div >= 64) {
        g_bgm.env_div = 0;
        g_bgm.lfo_phase = (g_bgm.lfo_phase + 1u) & 63u;

        g_bgm.lead_env  = (g_bgm.lead_env  * td->lead_dec) >> 8;
        g_bgm.arp_env   = (g_bgm.arp_env   * td->arp_dec)  >> 8;
        g_bgm.bass_env  = (g_bgm.bass_env  * td->bass_dec) >> 8;
        g_bgm.kick_env  = (g_bgm.kick_env  * 210) >> 8;
        g_bgm.kick_inc -= g_bgm.kick_inc >> 4;
        if (g_bgm.kick_inc < 0x00880000u) g_bgm.kick_inc = 0x00880000u; /* ~44 Hz sub floor */
        g_bgm.sidechain = (g_bgm.sidechain * 224) >> 8;
        g_bgm.snare_env = (g_bgm.snare_env * 176) >> 8;
        g_bgm.hat_env   = (g_bgm.hat_env   * 156) >> 8;

        if (g_bgm.bass_cut > 42) {
            g_bgm.bass_cut = 38 + (((g_bgm.bass_cut - 38) * 234) >> 8);
        }
        if (g_bgm.lead_cut > 64) {
            g_bgm.lead_cut = 58 + (((g_bgm.lead_cut - 58) * 238) >> 8);
        }
    }

    /* Ch 1: Signature Electro Lead */
    if (g_bgm.lead_env > 12) {
        int32_t raw;
        g_bgm.lead_ph += g_bgm.lead_inc;
        if (td->lead_mode == LEAD_FM_PLUCK) {
            /* 2-op metallic cyber FM pluck (ratio 2:1, index decays with lead_cut) */
            uint32_t mod_idx = (g_bgm.lead_ph >> 23) & 255u;
            int32_t  mod = (g_sin_lut[mod_idx] * (g_bgm.lead_cut >> 2)) >> 8;
            uint32_t car_idx = ((g_bgm.lead_ph >> 24) + (uint32_t)mod) & 255u;
            raw = (g_sin_lut[car_idx] * g_bgm.lead_env) >> 8;
        } else if (td->lead_mode == LEAD_SUPERSAW) {
            /* Dual detuned 2000s trance/house supersaw */
            int32_t s1, s2;
            g_bgm.lead_ph2 += g_bgm.lead_inc + (g_bgm.lead_inc >> 7);
            s1 = (int32_t)(g_bgm.lead_ph  >> 24) - 128;
            s2 = (int32_t)(g_bgm.lead_ph2 >> 24) - 128;
            raw = ((s1 + s2) * g_bgm.lead_env) >> 8;
        } else {
            /* Wide PWM hoover/rave stab with LFO pulse-width modulation */
            uint32_t pw = 76u + ((g_bgm.lfo_phase < 32u) ? (g_bgm.lfo_phase * 3u) : ((64u - g_bgm.lfo_phase) * 3u));
            int32_t p1 = ((g_bgm.lead_ph >> 24) < pw) ? 128 : -128;
            int32_t s2;
            g_bgm.lead_ph2 += g_bgm.lead_inc - (g_bgm.lead_inc >> 7);
            s2 = (int32_t)(g_bgm.lead_ph2 >> 24) - 128;
            raw = (((p1 + s2) >> 1) * g_bgm.lead_env) >> 7;
        }
        g_bgm.lead_lp += ((raw - g_bgm.lead_lp) * g_bgm.lead_cut) >> 8;
        synth_bus += g_bgm.lead_lp;
    }

    /* Ch 2: Sparse High-Tech Sine/Pulse Arp Accent */
    if (g_bgm.arp_env > 12) {
        int32_t s;
        g_bgm.arp_ph += g_bgm.arp_inc;
        s = g_sin_lut[g_bgm.arp_ph >> 24];
        synth_bus += (s * g_bgm.arp_env) >> 8;
    }

    /* Ch 3: Electro Bass with resonant-feel 1-pole LPF */
    if (g_bgm.bass_env > 12) {
        int32_t raw, fb, hp;
        g_bgm.bass_ph += g_bgm.bass_inc;
        if (td->bass_mode == BASS_ACID_303) {
            /* Sawtooth through resonant sweeping LPF */
            int32_t saw = (int32_t)(g_bgm.bass_ph >> 24) - 128;
            raw = (saw * g_bgm.bass_env) >> 7;
        } else if (td->bass_mode == BASS_REESE_DNB) {
            /* Dual detuned Reese sawtooth bass */
            int32_t s1, s2;
            g_bgm.bass_ph2 += g_bgm.bass_inc + (g_bgm.bass_inc >> 6);
            s1 = (int32_t)(g_bgm.bass_ph  >> 24) - 128;
            s2 = (int32_t)(g_bgm.bass_ph2 >> 24) - 128;
            raw = ((s1 + s2) * g_bgm.bass_env) >> 8;
        } else {
            /* Sub-Funk: warm fundamental sine + snappy octave-up pulse */
            int32_t sub = g_sin_lut[g_bgm.bass_ph >> 24];
            int32_t bite = (((g_bgm.bass_ph >> 23) & 255u) < 96u) ? 96 : -96;
            raw = (((sub * 3 + bite) >> 2) * g_bgm.bass_env) >> 8;
        }
        /* Fast integer 2-state resonant LPF (adds classic 303 squelch when bass_res > 80) */
        fb = (g_bgm.bass_bp * (int32_t)td->bass_res) >> 8;
        hp = raw - g_bgm.bass_lp - fb;
        g_bgm.bass_bp += (hp * g_bgm.bass_cut) >> 8;
        if (g_bgm.bass_bp > 16384) g_bgm.bass_bp = 16384;
        if (g_bgm.bass_bp < -16384) g_bgm.bass_bp = -16384;
        g_bgm.bass_lp += (g_bgm.bass_bp * g_bgm.bass_cut) >> 8;
        if (g_bgm.bass_lp > 16384) g_bgm.bass_lp = 16384;
        if (g_bgm.bass_lp < -16384) g_bgm.bass_lp = -16384;
        synth_bus += g_bgm.bass_lp;
    }

    /* Sidechain pump: kick cleanly ducks the synth bus so the 909 punches through! */
    sc_gain = 256 - g_bgm.sidechain;
    if (sc_gain < 96) sc_gain = 96;
    synth_bus = (synth_bus * sc_gain) >> 8;

    /* Ch 4a: Deep 909 Sine Pitch-Drop Kick */
    if (g_bgm.kick_env > 12) {
        g_bgm.kick_ph += g_bgm.kick_inc;
        drum_bus += (g_sin_lut[g_bgm.kick_ph >> 24] * g_bgm.kick_env) >> 8;
    }

    /* Ch 4b: Crisp High-Pass Filtered LFSR Snare/Clap & Metallic Hi-Hat */
    if (g_bgm.snare_env > 12 || g_bgm.hat_env > 12) {
        uint32_t bit = ((g_bgm.lfsr >> 0) ^ (g_bgm.lfsr >> 2) ^
                        (g_bgm.lfsr >> 3) ^ (g_bgm.lfsr >> 5)) & 1u;
        int32_t n = (g_bgm.lfsr & 1u) ? 1 : -1;
        int32_t hp_n = n - g_bgm.prev_noise; /* -2, 0, or +2 crisp metallic HPF */
        g_bgm.prev_noise = n;
        g_bgm.lfsr = (g_bgm.lfsr >> 1) | (bit << 15);
        if (g_bgm.snare_env > 12) {
            drum_bus += (n * g_bgm.snare_env) + ((hp_n * g_bgm.snare_env) >> 2);
        }
        if (g_bgm.hat_env > 12) {
            drum_bus += (hp_n * g_bgm.hat_env) >> 1;
        }
    }

    return synth_bus + drum_bus;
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

/* Crisp cyber-electro SFX level (10500 peak vs 14000 BGM so SFX stay punchy without drowning music!) */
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
        if (i < 48) {
            sample *= (float)i / 48.0f;
        }
        if (len - i < 128) {
            sample *= (float)(len - i) / 128.0f;
        }
        sample = dcg_clampf(sample, -1.0f, 1.0f);
        buf[i] = (int16_t)(sample * 10500.0f);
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
    /* Crisp futuristic UI tick */
    *ph += (880.0f + 420.0f * nt) / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_sine(*ph) * expf(-nt * 7.0f) * 0.52f;
}

static void gen_menu_confirm(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = (nt < 0.42f) ? 659.25f : 987.77f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.7f + osc_triangle(*ph * 2.0f) * 0.3f) * expf(-nt * 4.5f) * 0.55f;
}

static void gen_countdown_tick(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    *ph += 660.0f / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.75f + osc_triangle(*ph * 2.0f) * 0.25f) * expf(-nt * 6.0f) * 0.60f;
}

static void gen_countdown_go(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = (nt < 0.28f) ? 880.0f : 1318.5f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.65f + osc_triangle(*ph) * 0.35f) * (1.0f - nt * 0.75f) * 0.68f;
}

static void gen_hit_bump(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t;
    float freq = 210.0f * expf(-nt * 2.8f) + 55.0f;
    float n = ((float)(step_noise(l) & 255u) / 128.0f) - 1.0f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.78f + n * 0.22f) * expf(-nt * 7.0f) * 0.72f;
}

static void gen_dash(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t;
    /* Sleek AG-craft turbo whoosh */
    float n = ((float)(step_noise(l) & 255u) / 128.0f) - 1.0f;
    *ph += (380.0f + 780.0f * nt) / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.55f + n * 0.30f) * expf(-nt * 4.5f) * 0.55f;
}

static void gen_pickup(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = (nt < 0.35f) ? 880.0f : ((nt < 0.70f) ? 1174.66f : 1567.98f);
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_sine(*ph) * (1.0f - nt * 0.65f) * 0.58f;
}

static void gen_fall_out(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t;
    float freq = 520.0f * powf(0.16f, nt);
    float n = ((float)(step_noise(l) & 255u) / 128.0f) - 1.0f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.75f + n * 0.20f * nt) * (1.0f - nt * 0.6f) * 0.68f;
}

static void gen_win_fanfare(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    static const float notes[4] = { 523.25f, 659.25f, 783.99f, 1046.50f };
    int idx = (int)(nt * 4.0f);
    float local;
    if (idx > 3) idx = 3;
    local = nt * 4.0f - (float)idx;
    *ph += notes[idx] / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.6f + osc_triangle(*ph) * 0.4f) * (1.0f - local * 0.4f) * 0.62f;
}

static void gen_laser_duel(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = 1650.0f * expf(-nt * 3.8f) + 220.0f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.6f + osc_square(*ph) * 0.4f) * expf(-nt * 4.0f) * 0.55f;
}

static void gen_buzzer_fail(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    *ph += 125.0f / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_triangle(*ph) * 0.65f + osc_square(*ph * 1.05f) * 0.35f) * (1.0f - nt * 0.5f) * 0.55f;
}

bool audio_synth_init(void) {
    int i;
    if (g_synth_ready) {
        return true;
    }
    memset(g_sfx, 0, sizeof(g_sfx));
    memset(g_voices, 0, sizeof(g_voices));
    memset(g_sfx_cooldown, 0, sizeof(g_sfx_cooldown));
    for (i = 0; i < 256; ++i) {
        float v = sinf(((float)i / 256.0f) * DCG_TAU) * 256.0f;
        int iv = (int)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
        if (iv > 256) iv = 256;
        if (iv < -256) iv = -256;
        g_sin_lut[i] = (int16_t)iv;
    }
    bgm_reset(BGM_TRACK_MENU);

    build_sfx(SFX_MENU_MOVE,      0.05f, gen_menu_move);
    build_sfx(SFX_MENU_CONFIRM,   0.14f, gen_menu_confirm);
    build_sfx(SFX_COUNTDOWN_TICK, 0.12f, gen_countdown_tick);
    build_sfx(SFX_COUNTDOWN_GO,   0.22f, gen_countdown_go);
    build_sfx(SFX_HIT_BUMP,       0.14f, gen_hit_bump);
    build_sfx(SFX_DASH,           0.15f, gen_dash);
    build_sfx(SFX_PICKUP,         0.16f, gen_pickup);
    build_sfx(SFX_FALL_OUT,       0.38f, gen_fall_out);
    build_sfx(SFX_WIN_FANFARE,    0.58f, gen_win_fanfare);
    build_sfx(SFX_LASER_DUEL,     0.18f, gen_laser_duel);
    build_sfx(SFX_BUZZER_FAIL,    0.24f, gen_buzzer_fail);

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
    memset(g_sfx_cooldown, 0, sizeof(g_sfx_cooldown));
    memset(&g_bgm, 0, sizeof(g_bgm));
    g_synth_ready = false;
}

void audio_mixer_play(dcg_sfx_id_t id, float volume, float pitch) {
    int i;
    int slot = -1;
    uint32_t best_pos = 0u;
    bool is_flow_cue = false;

    if (!g_synth_ready || id < 0 || id >= SFX_COUNT || !g_sfx[id].samples) {
        return;
    }

    /* Route 10 distinct 2000s Electro tracks via pitch bands on natural flow SFX */
    if (id == SFX_COUNTDOWN_GO && pitch >= 0.95f && pitch <= 1.05f) {
        bgm_track_id_t target = (pitch < 0.97f) ? BGM_TRACK_VOLCANO_BRAWL
                              : (pitch < 0.99f) ? BGM_TRACK_RABBIDS_FUNK
                              : (pitch <= 1.01f) ? BGM_TRACK_CYBER_ACTION
                              : (pitch < 1.03f) ? BGM_TRACK_DISCO_FEVER
                                                : BGM_TRACK_CRYSTAL_STAR;
        bgm_reset(target);
        is_flow_cue = true;
    } else if (id == SFX_WIN_FANFARE) {
        bgm_reset(BGM_TRACK_VICTORY);
        is_flow_cue = true;
    } else if (id == SFX_MENU_CONFIRM) {
        is_flow_cue = true;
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

    /* Anti-spam gate: prevent 8 bots from stacking identical SFX within ~60 ms */
    if (!is_flow_cue && g_sfx_cooldown[id] > 0) {
        return;
    }
    g_sfx_cooldown[id] = DCG_SFX_COOLDOWN_SMP;

    /* Cap active SFX polyphony to 4 crisp voices so SFX never muddy the Electro BGM */
    for (i = 0; i < DCG_ACTIVE_SFX_CAP; ++i) {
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
        float clamped_vol   = dcg_clampf(volume, 0.0f, 1.25f);
        g_voices[slot].active  = true;
        g_voices[slot].sfx     = id;
        g_voices[slot].pos_fp  = 0u;
        g_voices[slot].step_fp = (uint32_t)(clamped_pitch * 65536.0f + 0.5f);
        g_voices[slot].vol_q8  = (int32_t)(clamped_vol * 256.0f + 0.5f);
    }
}

/* Pure integer Q16.16/Q8 audio mixer + 2000s Electro synth (zero float ops, zero divisions) */
void audio_mixer_render(int16_t *out_mono, int frame_count) {
    int i, v;
    int active_cnt = 0;
    if (!out_mono || frame_count <= 0) return;

    if (!g_synth_ready) {
        memset(out_mono, 0, (size_t)frame_count * sizeof(int16_t));
        return;
    }

    /* Tick per-SFX cooldowns once per buffer */
    for (i = 0; i < SFX_COUNT; ++i) {
        if (g_sfx_cooldown[i] > 0) {
            g_sfx_cooldown[i] -= frame_count;
            if (g_sfx_cooldown[i] < 0) g_sfx_cooldown[i] = 0;
        }
    }

    for (v = 0; v < DCG_ACTIVE_SFX_CAP; ++v) {
        if (g_voices[v].active) ++active_cnt;
    }

    for (i = 0; i < frame_count; ++i) {
        int32_t acc = bgm_render_sample();

        if (active_cnt > 0) {
            for (v = 0; v < DCG_ACTIVE_SFX_CAP; ++v) {
                synth_voice_t *vc = &g_voices[v];
                const synth_sfx_t *sfx;
                uint32_t idx0;
                int32_t s0, s1, frac, interp;

                if (!vc->active) continue;
                sfx = &g_sfx[vc->sfx];
                idx0 = vc->pos_fp >> 16;
                if ((int)idx0 >= sfx->length || !sfx->samples) {
                    vc->active = false;
                    --active_cnt;
                    continue;
                }
                s0 = (int32_t)sfx->samples[idx0];
                s1 = ((int)(idx0 + 1u) < sfx->length) ? (int32_t)sfx->samples[idx0 + 1u] : s0;
                frac = (int32_t)((vc->pos_fp >> 8) & 0xFFu);
                interp = s0 + (((s1 - s0) * frac) >> 8);
                acc += (interp * vc->vol_q8) >> 8;
                vc->pos_fp += vc->step_fp;
            }
        }

        /* Fast integer soft-clip limiter (linear below 24576, 2:1 knee above, zero harsh wrap) */
        if (acc > 24576) {
            acc = 24576 + ((acc - 24576) >> 1);
            if (acc > 32767) acc = 32767;
        } else if (acc < -24576) {
            acc = -24576 + ((acc + 24576) >> 1);
            if (acc < -32767) acc = -32767;
        }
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
