#include "core/audio_synth.h"
#include "core/math3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DCG_ACTIVE_SFX_CAP   4
#define DCG_SFX_COOLDOWN_SMP 1320  /* ~60 ms anti-spam gate for 8-player chaos */

/* Drum bit flags for 64-step breakbeat & turntablism patterns */
#define DR_KICK    0x01u  /* Slammed 909/Breakbeat kick + transient click */
#define DR_CH      0x02u  /* Tight 16th-note metallic hi-hat */
#define DR_SNARE   0x04u  /* Cracking pitched-body + wire breakbeat snare */
#define DR_OH      0x08u  /* Open hi-hat / ride crash */
#define DR_GHOST   0x10u  /* Syncopated Amen/SSX ghost snare / roll */
#define DR_SCRATCH 0x20u  /* Mix Master Mike style vinyl turntable scratch chop */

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
    BASS_FUNK_SLAP = 0, /* Punchy saturated octave-slap electro-funk (Rasmus / SSX) */
    BASS_ACID_303,      /* Overdriven screaming TB-303 acid sawtooth (FSOL / John Morgan) */
    BASS_REESE_DNB      /* Snarling dual-detuned + sub Reese bass (WipEout 2097 DnB/Jungle) */
} bgm_bass_mode_t;

typedef enum bgm_lead_mode_t {
    LEAD_RAVE_STAB = 0, /* 3-voice stacked minor/5th rave power-chord stab (SSX / Prodigy) */
    LEAD_FM_ACID,       /* Aggressive metallic FSOL / WipEout 2097 FM overdrive riff */
    LEAD_SUPERSAW       /* High-energy detuned 2000s anthem supersaw */
} bgm_lead_mode_t;

typedef struct bgm_state_t {
    bgm_track_id_t track;
    int            step;
    int32_t        step_samples_rem;
    int32_t        env_div;
    uint32_t       loop_count;
    uint32_t       lfo_phase;

    /* Ch 1: Signature Rave Stab / FM Acid / Supersaw Lead */
    uint32_t       lead_ph;
    uint32_t       lead_ph2;
    uint32_t       lead_ph3;
    uint32_t       lead_inc;
    int32_t        lead_env;
    int32_t        lead_lp;
    int32_t        lead_cut;

    /* Ch 2: Driving 16th-Note Syncopated Pulse/Acid Arp */
    uint32_t       arp_ph;
    uint32_t       arp_inc;
    int32_t        arp_env;

    /* Ch 3: Overdriven Electro/Acid/Reese Bass + resonant 2-state LPF */
    uint32_t       bass_ph;
    uint32_t       bass_ph2;
    uint32_t       bass_inc;
    int32_t        bass_env;
    int32_t        bass_lp;
    int32_t        bass_bp;
    int32_t        bass_cut;

    /* Ch 4: Slammed Breakbeat Kit (Kick + Click + Pitched Snare + Wire + Hats + Vinyl Scratch) */
    uint32_t       kick_ph;
    uint32_t       kick_inc;
    int32_t        kick_env;
    int32_t        kick_click;
    int32_t        sidechain;   /* 0..256 pump depth driven by kick */
    uint32_t       snare_ph;
    uint32_t       snare_inc;
    int32_t        snare_env;
    int32_t        snare_body;
    int32_t        hat_env;
    uint32_t       scratch_ph;
    uint32_t       scratch_inc;
    int32_t        scratch_env;
    int32_t        scratch_t;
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
    int32_t         step_samples;    /* 16th-note length at 22050 Hz */
    bgm_bass_mode_t bass_mode;
    bgm_lead_mode_t lead_mode;
    uint8_t         sidechain_depth; /* 0..176: how deeply kick pumps synth bus */
    uint8_t         bass_res;        /* 0..172: TB-303 filter resonance feedback */
    uint8_t         drive;           /* 0..3: integer overdrive grit on bass/lead */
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
    uint8_t         drums[BGM_LEN];
} bgm_track_def_t;

/* Compact drum shorthands for readable breakbeat charts */
#define K  (DR_KICK)
#define KH (DR_KICK | DR_CH)
#define KO (DR_KICK | DR_OH)
#define H  (DR_CH)
#define O  (DR_OH)
#define S  (DR_SNARE | DR_CH)
#define SO (DR_SNARE | DR_OH)
#define KS (DR_KICK | DR_SNARE)
#define G  (DR_GHOST | DR_CH)
#define X  (DR_SCRATCH)
#define KX (DR_KICK | DR_SCRATCH)
#define SX (DR_SNARE | DR_SCRATCH)

/* 10 High-Adrenaline WipEout 2097 / SSX Tricky Tracks (136-170 BPM + exact 125.0 BPM Funk)
 * Inspired by FSOL ("We Have Explosive"), Mix Master Mike, Rasmus, John Morgan & Prodigy.
 * Note index: 0=C2, 12=C3, 24=C4, 36=C5, 47=B5 ; -1=REST, -2=HOLD */
static const bgm_track_def_t BGM_TRACKS[BGM_TRACK_COUNT] = {
    /* 0: BGM_TRACK_MENU — SSX Tricky Big-Beat Turntablism (136 BPM, E minor — Mix Master Mike / Rasmus) */
    {
        2432, BASS_FUNK_SLAP, LEAD_RAVE_STAB, 140, 118, 2,
        4200, 1950, 5200, 5600, 224, 194, 234, 0x02B00000u,
        {
            28,-1,28,31, -1,35,33,31,  28,-1,-1,31, 35,-1,38,35,
            28,-1,28,31, -1,35,38,35,  33,-1,31,-1, 28,-1,26,-1,
            40,-1,40,38, -1,35,38,40,  43,-1,40,-1, 38,-1,35,33,
            31,-1,33,35, -1,38,35,31,  28,-1,31,35, 40,-1,-1,-1
        },
        {
            28,31,35,31, 28,35,40,35,  28,31,35,38, 35,31,28,31,
            26,28,33,28, 26,33,38,33,  24,28,31,35, 28,31,35,38,
            40,35,31,35, 40,38,35,31,  43,40,35,31, 38,35,31,28,
            31,35,38,35, 33,35,38,40,  28,31,35,38, 40,38,35,31
        },
        {
             4, 4,16, 4,  7,-1,16, 7,   4, 4,16, 7, 11,-1,14,11,
             4, 4,16, 4,  7,-1,19, 7,   2,-1,14, 2,  4, 7,11,14,
             0, 0,12, 0,  4,-1,16, 4,   7, 7,19, 7,  9,-1,21, 9,
             4, 4,16, 7,  9, 9,21, 9,   2, 4, 7,11, 16,-1,14,11
        },
        {
            KH,H,KO,G,  S,H,O,K,   KH,G,K,H,   S,H,X,G,
            KH,H,KO,G,  S,H,O,K,   KH,X,K,G,   S,G,SX,O,
            KH,H,KO,G,  S,H,O,K,   KH,G,K,H,   S,H,X,G,
            KH,H,K,G,   S,G,K,S,   KX,H,K,G,   S,G,S,SX
        }
    },

    /* 1: BGM_TRACK_BOARD_TROPICAL (NEO-PALM BAY) — SSX Alpine Breakbeat Funk (140 BPM, F minor — John Morgan / Rasmus) */
    {
        2362, BASS_FUNK_SLAP, LEAD_SUPERSAW, 148, 108, 2,
        4150, 2000, 5150, 5600, 230, 198, 232, 0x02C00000u,
        {
            29,-1,32,36, -1,34,32,29,  36,-1,39,36, 34,-1,32,-1,
            41,-1,39,36, -1,34,36,39,  41,-1,44,-1, 41,-1,39,36,
            29,32,36,-1, 39,36,34,32,  36,-1,41,-1, 39,36,34,32,
            34,-1,36,39, 41,-1,44,41,  39,-1,36,32, 29,-1,36,-1
        },
        {
            29,36,32,36, 29,36,39,36,  34,41,36,41, 34,39,36,32,
            32,39,36,39, 32,39,44,39,  29,36,32,36, 36,39,41,44,
            29,36,39,36, 32,39,41,39,  34,41,44,41, 36,41,39,36,
            32,36,39,41, 34,39,41,44,  36,39,41,36, 29,32,36,41
        },
        {
             5, 5,17, 5,  8,-1,17, 8,  10,10,22,10, 12,-1,20,12,
             8, 8,20, 8, 10,-1,22,10,   5, 5,17, 8, 12,15,17,20,
             5,17, 5,17,  8,20, 8,20,  10,22,10,22, 12,24,15,20,
             8,20,10,22, 12,24,10,22,   8,20,12,17,  5, 8,12,17
        },
        {
            KH,H,O,K,   S,H,O,G,   KH,G,KO,H,  S,H,O,X,
            KH,H,O,K,   S,H,O,G,   KH,H,K,G,   S,G,SX,O,
            KH,H,O,K,   S,H,O,G,   KH,G,KO,H,  S,H,O,X,
            KH,H,K,H,   S,G,O,K,   KX,G,K,S,   S,G,S,SX
        }
    },

    /* 2: BGM_TRACK_BOARD_VOLCANO (FORGE REACTOR) — WipEout 2097 Acid Breakbeat (148 BPM, D minor — FSOL) */
    {
        2235, BASS_ACID_303, LEAD_FM_ACID, 136, 162, 3,
        4250, 2050, 5350, 5800, 226, 192, 238, 0x02F00000u,
        {
            26,26,-1,29, 33,-1,32,29,  26,-1,29,33, 34,-1,33,29,
            26,26,-1,29, 38,-1,36,34,  33,-1,31,29, 26,-1,29,33,
            38,-1,38,36, 34,-1,33,31,  34,-1,38,-1, 37,-1,34,33,
            38,36,34,33, 31,29,26,29,  33,-1,37,38, 41,-1,38,-1
        },
        {
            26,33,38,33, 26,34,38,34,  26,33,37,33, 26,29,33,38,
            26,33,38,33, 29,34,41,34,  31,34,38,34, 33,37,41,37,
            38,33,29,33, 34,29,26,29,  38,34,31,34, 37,33,29,33,
            38,36,34,33, 31,29,26,29,  33,37,38,41, 38,37,33,29
        },
        {
             2, 2,14, 2,  5,14, 2, 5,   2, 2,14, 3,  2,14, 5, 7,
             2, 2,14, 2, 10,22,10, 5,   7,19, 7, 9,  2, 5, 7, 9,
             2,14, 2,14,  5,17, 5,17,  10,22,10,22,  9,21,13,21,
             2,14, 3,15,  5,17, 7,19,   9,21,10,22, 13,21, 9,14
        },
        {
            KH,H,K,G,   S,H,O,K,   H,K,G,K,    S,H,G,O,
            KH,H,K,G,   S,G,O,K,   KH,G,K,S,   S,G,S,O,
            KH,H,K,G,   S,H,O,K,   H,K,G,K,    S,H,X,O,
            KH,G,K,G,   S,G,K,S,   KH,S,K,S,   G,S,S,SO
        }
    },

    /* 3: BGM_TRACK_BOARD_COSMIC (ORBITAL GRID) — WipEout 3 Hyper-Trance / Tech-Step (154 BPM, E minor) */
    {
        2148, BASS_REESE_DNB, LEAD_FM_ACID, 140, 128, 2,
        4200, 2150, 5200, 5700, 232, 206, 240, 0x02C00000u,
        {
            40,-1,40,35, 38,-1,40,43,  40,-1,38,35, 31,-1,35,38,
            36,-1,36,31, 35,-1,36,40,  38,-1,35,31, 33,-1,35,38,
            40,43,47,-1, 45,43,40,38,  40,-1,43,47, 45,-1,43,40,
            36,-1,38,40, 43,-1,40,38,  35,-1,38,39, 40,-1,47,-1
        },
        {
            28,35,40,35, 28,35,43,35,  28,35,40,38, 35,31,28,35,
            24,31,36,31, 24,31,40,31,  26,31,38,31, 26,33,38,33,
            28,35,40,43, 28,35,47,43,  26,33,38,42, 26,33,45,42,
            24,31,36,40, 26,33,38,43,  23,30,35,39, 28,35,40,47
        },
        {
             4,16,16, 4, 16, 4,19,16,   4,16,16, 4, 19, 4,16,14,
             0,12,12, 0, 12, 0,16,12,   2,14,14, 2, 14, 2,19,14,
             4,16,16, 4, 16, 4,19,16,   2,14,14, 2, 18, 2,14,18,
             0,12,12, 0,  2,14,14, 2,   0,12,11,23,  4,16,19,16
        },
        {
            KH,H,O,H,   S,H,O,K,   KH,H,O,H,   S,H,O,G,
            KH,H,O,H,   S,H,O,K,   KH,G,O,K,   S,G,S,O,
            KH,H,O,H,   S,H,O,K,   KH,H,O,H,   S,H,O,G,
            KH,H,O,K,   S,G,O,K,   KH,G,S,G,   S,S,O,SO
        }
    },

    /* 4: BGM_TRACK_CYBER_ACTION — WipEout 2097 Full-Throttle Jungle / DnB (170 BPM, G minor) */
    {
        1946, BASS_REESE_DNB, LEAD_FM_ACID, 128, 138, 3,
        4350, 2100, 5450, 5900, 220, 194, 246, 0x03100000u,
        {
            31,-1,34,38, -1,37,34,31,  38,-1,34,31, 34,-1,38,43,
            34,-1,38,41, -1,43,41,38,  36,-1,38,34, 31,-1,34,38,
            43,-1,41,38, 43,-1,41,38,  36,38,41,-1, 43,-1,46,43,
            43,41,38,37, 34,31,34,38,  41,-1,38,34, 31,-1,43,-1
        },
        {
            31,38,43,38, 31,34,38,34,  31,38,43,46, 43,38,34,31,
            34,41,46,41, 34,38,41,38,  36,41,43,41, 31,34,38,43,
            43,38,34,38, 43,41,38,34,  36,38,41,43, 41,38,36,34,
            43,41,38,34, 31,34,38,41,  43,38,34,31, 34,38,43,46
        },
        {
             7,-2,-2, 7, 10,-2, 7,10,   7,-2,-2,10, 12,-2,10, 7,
             3,-2,-2, 3,  5,-2, 3, 5,   7,-2,-2, 5,  7,-2,10,12,
             7,-2,-2,10, 14,-2,12,10,   8,-2,-2, 7,  5,-2, 7,10,
             3,-2, 5,-2,  7,-2,10,-2,  12,-1,10, 7, 14,-2, 7,-1
        },
        {
            /* Blistering 170 BPM Amen / Jungle 2-step breakbeat with ghost rolls */
            KH,H,O,G,   S,G,O,K,   H,G,K,H,    S,G,O,G,
            KH,H,O,G,   S,G,O,K,   H,K,G,S,    S,G,S,O,
            KH,H,O,G,   S,G,O,K,   H,G,K,H,    S,G,X,G,
            KH,G,O,K,   S,G,K,G,   K,S,G,K,    S,G,S,SO
        }
    },

    /* 5: BGM_TRACK_RABBIDS_FUNK — Mix Master Mike Turntable Big Beat (138 BPM, C minor — SSX Tricky) */
    {
        2397, BASS_FUNK_SLAP, LEAD_RAVE_STAB, 148, 134, 2,
        4300, 1950, 5300, 5800, 224, 194, 232, 0x02D00000u,
        {
            36,-1,39,42, -1,39,36,34,  36,-1,-1,31, 36,-1,39,43,
            36,-1,39,41, 43,-1,41,39,  36,-1,34,31, 36,-1,31,-1,
            48,-1,46,43, -1,41,39,41,  43,-1,46,-1, 43,-1,41,39,
            43,41,39,36, 34,31,34,36,  39,-1,41,43, 48,-1,-1,-1
        },
        {
            36,39,43,39, 36,42,43,39,  34,39,43,39, 31,36,39,43,
            36,39,43,46, 43,41,39,36,  34,36,39,36, 31,34,36,39,
            48,43,39,43, 46,43,41,39,  41,43,46,43, 39,41,43,46,
            43,39,36,39, 34,36,39,41,  31,34,36,39, 43,46,48,43
        },
        {
            12,12,24,15, 17,18,17,15,  12,12,15,12, 10,12, 7,10,
            12,12,24,15, 19,17,15,12,  10,10,12,10,  7,10,12,15,
             5, 5,17, 5,  8, 8,20, 8,  10,10,22,10,  7, 7,19,10,
            12,15,17,19, 15,17,19,22,  10,12, 7,10, 12,15,24,12
        },
        {
            /* Heavy SSX Turntablism Big Beat + frequent vinyl scratch chops */
            KH,H,O,K,   S,H,X,K,   KH,G,K,X,   S,H,O,G,
            KH,H,O,K,   S,G,X,K,   KX,H,K,G,   S,X,SX,O,
            KH,H,O,K,   S,H,X,K,   KH,G,K,X,   S,H,O,G,
            KH,G,K,K,   S,G,X,K,   KX,X,K,S,   S,G,SX,SO
        }
    },

    /* 6: BGM_TRACK_DISCO_FEVER — SSX Tricky Electro-Funk Big Beat (EXACT 125.0 BPM = 2646 smp/step for mg_rhythm_bwaah!) */
    {
        2646, BASS_FUNK_SLAP, LEAD_RAVE_STAB, 156, 122, 2,
        4250, 2000, 5250, 5800, 228, 198, 232, 0x02C00000u,
        {
            33,-1,36,40, -1,38,36,33,  40,-1,43,40, 38,-1,36,33,
            31,-1,33,36, -1,38,36,33,  35,-1,38,35, 33,-1,31,-1,
            45,-1,43,40, -1,38,40,43,  45,-1,48,-1, 45,-1,43,40,
            38,40,43,40, 36,38,40,36,  33,-1,36,40, 45,-1,40,-1
        },
        {
            33,40,36,40, 33,40,45,40,  36,43,40,43, 38,45,40,36,
            31,38,35,38, 31,38,43,38,  33,40,36,40, 35,40,38,33,
            45,40,36,40, 43,40,38,40,  45,43,40,36, 40,43,45,48,
            38,43,40,36, 36,40,38,33,  33,36,40,43, 45,43,40,36
        },
        {
             9, 9,21, 9, 12,-1,21,12,   9, 9,21,12, 16,14,12, 9,
             7, 7,19, 7, 11,-1,19,11,   7, 7,19,11, 14,12,11, 7,
             5, 5,17, 5,  9,-1,21, 9,   7, 7,19, 7, 11,14,19,14,
             9,21, 7,19,  5,17, 7,19,   4,16, 7,19,  9,12,21, 9
        },
        {
            /* Exact 125.0 BPM (beat every 4 steps) slammed funk-breakbeat + scratches */
            KH,H,KO,G,  S,H,O,K,   KH,G,KO,H,  S,H,O,X,
            KH,H,KO,G,  S,H,O,K,   KH,X,KO,G,  S,G,SX,O,
            KH,H,KO,G,  S,H,O,K,   KH,G,KO,H,  S,H,O,X,
            KH,H,KO,K,  S,G,O,K,   KX,G,KO,S,  S,G,S,SX
        }
    },

    /* 7: BGM_TRACK_VOLCANO_BRAWL — FSOL / Prodigy Industrial Rave Breakbeat (156 BPM, C# minor) */
    {
        2120, BASS_ACID_303, LEAD_RAVE_STAB, 144, 170, 3,
        4400, 2050, 5500, 6000, 222, 190, 238, 0x03200000u,
        {
            25,25,-1,28, 32,-1,31,28,  25,28,32,-1, 37,-1,35,32,
            25,25,-1,28, 37,-1,35,32,  31,-1,28,25, 32,-1,31,28,
            37,-1,37,35, 32,-1,31,28,  32,35,37,-1, 40,-1,37,35,
            37,35,32,31, 28,25,28,32,  35,-1,37,40, 44,-1,37,-1
        },
        {
            25,32,37,32, 25,31,37,31,  25,28,32,37, 32,28,25,28,
            25,32,37,40, 37,35,32,28,  25,31,35,31, 28,32,37,32,
            37,32,28,32, 35,32,28,25,  37,35,32,28, 40,37,35,32,
            37,35,32,28, 25,28,32,35,  37,40,44,40, 37,35,32,28
        },
        {
             1, 1,13, 1,  4,13, 1, 4,   1, 1,13, 6,  7,19, 6, 4,
             1, 1,13, 1,  8,20, 8, 6,   4,16, 4, 1,  6, 7, 8,11,
             1,13, 1,13,  4,16, 4,16,   8,20, 8,20, 11,23, 8,20,
             1,13, 4,16,  6,18, 8,20,   1, 4, 6, 8, 11,13,20,13
        },
        {
            KH,H,K,G,   S,G,O,K,   K,G,K,H,    S,G,O,K,
            KH,H,K,G,   S,G,O,K,   KH,K,S,G,   S,G,S,SO,
            KH,H,K,G,   S,G,O,K,   K,G,K,X,    S,G,O,K,
            KH,G,K,K,   S,G,K,S,   KS,G,K,S,   S,S,SO,SX
        }
    },

    /* 8: BGM_TRACK_CRYSTAL_STAR — High-Velocity Liquid DnB / SSX Speed (168 BPM, A minor) */
    {
        1969, BASS_REESE_DNB, LEAD_SUPERSAW, 132, 120, 2,
        4250, 2150, 5300, 5750, 230, 204, 244, 0x02F00000u,
        {
            33,-1,36,40, -1,43,40,36,  38,-1,40,43, 45,-1,43,40,
            36,-1,40,43, -1,45,43,40,  38,-1,36,33, 31,-1,33,36,
            45,-1,43,40, 45,-1,48,45,  43,-1,40,38, 40,-1,43,45,
            43,40,38,36, 33,36,40,43,  45,-1,43,40, 45,-1,48,-1
        },
        {
            33,40,45,40, 33,36,40,45,  38,43,45,43, 38,40,45,43,
            36,40,43,40, 36,43,48,43,  31,38,43,38, 31,35,38,43,
            45,40,36,40, 45,43,40,36,  43,38,35,38, 43,40,38,35,
            36,40,43,45, 38,40,43,48,  33,36,40,45, 43,40,45,48
        },
        {
             9,-2,-2, 9, 12,-2, 9,12,   5,-2,-2, 5,  7,-2, 5, 7,
             0,-2,-2, 0,  4,-2, 0, 4,   7,-2,-2, 7, 11,-2, 7,11,
             9,-2,-2,12, 16,-2,12, 9,   5,-2,-2, 9,  7,-2,11,14,
             0,-2, 4,-2,  7,-2,11,-2,   9,-2,12,16, 21,-2,16,12
        },
        {
            KH,H,O,G,   S,G,O,K,   H,G,K,H,    S,G,O,G,
            KH,H,O,G,   S,G,O,K,   H,K,G,H,    S,G,S,O,
            KH,H,O,G,   S,G,O,K,   H,G,K,H,    S,G,O,X,
            KH,G,O,K,   S,G,K,G,   K,S,G,K,    S,G,S,SO
        }
    },

    /* 9: BGM_TRACK_VICTORY — SSX Anthem Big-Beat Champion Fanfare (142 BPM, C major / Mixolydian) */
    {
        2329, BASS_FUNK_SLAP, LEAD_SUPERSAW, 144, 112, 2,
        4350, 2050, 5200, 5750, 232, 200, 234, 0x02D00000u,
        {
            36,-1,40,43, -1,48,43,40,  45,-1,43,40, 43,-1,48,-1,
            43,-1,45,48, -1,45,43,40,  38,-1,40,43, 40,-1,36,-1,
            48,-1,48,45, 43,-1,45,48,  46,-1,45,43, 45,-1,48,-1,
            48,45,43,40, 43,45,48,43,  45,-1,43,40, 48,-1,-1,-1
        },
        {
            36,40,43,48, 36,40,43,48,  41,45,48,45, 43,45,48,43,
            38,43,45,43, 40,43,48,43,  38,41,43,45, 36,40,43,48,
            48,43,40,43, 45,41,38,41,  46,43,38,43, 45,43,40,43,
            48,45,43,40, 43,45,48,45,  43,40,36,40, 43,45,48,48
        },
        {
            12,12,24,12, 16,12,19,16,   5, 5,17, 5,  7,19,12, 7,
            12,12,24,16, 17,17,22,17,   7, 7,19,11, 12,16,19,24,
            12,24,12,24, 17,24,17,24,  10,22,10,22,  7,19,11,19,
            12,16,19,24, 17,19,22,24,   7,11,14,19, 12,16,19,24
        },
        {
            KH,H,O,K,   S,H,O,K,   KH,G,O,K,   S,H,O,X,
            KH,H,O,K,   S,G,O,K,   KH,X,K,G,   S,G,SX,O,
            KH,H,O,K,   S,H,O,K,   KH,G,O,K,   S,H,O,X,
            KH,G,K,K,   S,G,O,K,   KX,G,K,S,   S,G,SX,SO
        }
    }
};

#undef K
#undef KH
#undef KO
#undef H
#undef O
#undef S
#undef SO
#undef KS
#undef G
#undef X
#undef KX
#undef SX

static void bgm_reset(bgm_track_id_t track) {
    if (track < 0 || track >= BGM_TRACK_COUNT) track = BGM_TRACK_MENU;
    memset(&g_bgm, 0, sizeof(g_bgm));
    g_bgm.track = track;
    g_bgm.step = 0;
    g_bgm.step_samples_rem = 0;
    g_bgm.lfsr = 0xACE1u;
    g_bgm.lead_cut = 148;
    g_bgm.bass_cut = 132;
}

static void bgm_trigger_step(void) {
    const bgm_track_def_t *td = &BGM_TRACKS[g_bgm.track];
    int s = g_bgm.step;
    int8_t n_lead = td->lead[s];
    int8_t n_arp  = td->arp[s];
    int8_t n_bass = td->bass[s];
    uint8_t dm    = td->drums[s];
    bool chorus_bar = ((g_bgm.loop_count & 1u) != 0u);
    bool fill_bar   = (s >= 48);

    /* Dynamic 4-bar + chorus arrangement lift: opens filter & adds hype fills */
    if (chorus_bar && (s & 15) == 14 && (dm & DR_SCRATCH) == 0u) {
        dm |= DR_GHOST;
    }

    if (n_lead >= 0 && n_lead < 48) {
        g_bgm.lead_inc = BGM_NOTE_INC_Q32[n_lead];
        g_bgm.lead_env = td->lead_peak + (chorus_bar ? 350 : 0);
        g_bgm.lead_cut = (fill_bar ? 218 : (chorus_bar ? 196 : 168)) + ((s & 7) * 5);
    } else if (n_lead == BGM_REST) {
        g_bgm.lead_env = (g_bgm.lead_env * 5) >> 3;
    }

    if (n_arp >= 0 && n_arp < 48) {
        g_bgm.arp_inc = BGM_NOTE_INC_Q32[n_arp];
        g_bgm.arp_env = td->arp_peak + (chorus_bar ? 250 : 0);
    } else if (n_arp == BGM_REST) {
        g_bgm.arp_env >>= 1;
    }

    if (n_bass >= 0 && n_bass < 48) {
        g_bgm.bass_inc = BGM_NOTE_INC_Q32[n_bass];
        g_bgm.bass_env = td->bass_peak;
        if (td->bass_mode == BASS_ACID_303) {
            /* Screaming acid 303 cutoff sweep climbing across bar & fill */
            int32_t sweep = 96 + ((s & 15) * 6) + (fill_bar ? 36 : 0) + (chorus_bar ? 20 : 0);
            g_bgm.bass_cut = (sweep > 224) ? 224 : sweep;
        } else if (td->bass_mode == BASS_REESE_DNB) {
            g_bgm.bass_cut = (fill_bar || chorus_bar) ? 168 : 138;
        } else {
            g_bgm.bass_cut = (fill_bar || chorus_bar) ? 184 : 156;
        }
    } else if (n_bass == BGM_REST) {
        g_bgm.bass_env = (g_bgm.bass_env * 5) >> 3;
    }

    if (dm & DR_KICK) {
        g_bgm.kick_ph    = 0u;
        g_bgm.kick_inc   = td->kick_start_inc;
        g_bgm.kick_env   = td->kick_peak;
        g_bgm.kick_click = 2600; /* Hard punchy beater transient */
        g_bgm.sidechain  = (int32_t)td->sidechain_depth;
    }
    if (dm & DR_SNARE) {
        g_bgm.snare_ph   = 0u;
        g_bgm.snare_inc  = 0x03200000u; /* ~270 Hz snapping drum shell -> 150 Hz */
        g_bgm.snare_body = 3100;
        g_bgm.snare_env  = 2950;
    } else if (dm & DR_GHOST) {
        g_bgm.snare_ph   = 0u;
        g_bgm.snare_inc  = 0x03A00000u;
        g_bgm.snare_body = 1450;
        g_bgm.snare_env  = 1600;
    }
    if (dm & DR_OH) {
        g_bgm.hat_env = 2150;
    } else if (dm & DR_CH) {
        g_bgm.hat_env = 1280;
    }
    if (dm & DR_SCRATCH) {
        /* Mix Master Mike vinyl scratch chop: rapid forward-back pitch gesture */
        g_bgm.scratch_ph  = 0u;
        g_bgm.scratch_inc = 0x05800000u;
        g_bgm.scratch_env = 3200;
        g_bgm.scratch_t   = 0;
    }

    g_bgm.step = (g_bgm.step + 1) & (BGM_LEN - 1);
    if (g_bgm.step == 0) {
        ++g_bgm.loop_count;
    }
    g_bgm.step_samples_rem = td->step_samples;
}

/* Fast integer soft-saturation overdrive for gritty WipEout / SSX analog punch */
static int32_t sat_drive(int32_t x, uint8_t amount) {
    if (amount == 0u) return x;
    x += (x * (int32_t)amount) >> 2;
    if (x > 6400) {
        x = 6400 + ((x - 6400) >> 2);
        if (x > 11000) x = 11000;
    } else if (x < -6400) {
        x = -6400 + ((x + 6400) >> 2);
        if (x < -11000) x = -11000;
    }
    return x;
}

/* Pure integer WipEout 2097 / SSX Tricky synth renderer (0 float, 0 division per sample) */
static int32_t bgm_render_sample(void) {
    const bgm_track_def_t *td = &BGM_TRACKS[g_bgm.track];
    int32_t synth_bus = 0;
    int32_t drum_bus  = 0;
    int32_t sc_gain;

    if (g_bgm.step_samples_rem <= 0) {
        bgm_trigger_step();
    }
    --g_bgm.step_samples_rem;

    /* Control-rate envelope & pitch-drop update every 64 samples (~345 Hz) */
    if (++g_bgm.env_div >= 64) {
        g_bgm.env_div = 0;
        g_bgm.lfo_phase += 7u;

        g_bgm.lead_env = (g_bgm.lead_env * td->lead_dec) >> 8;
        g_bgm.arp_env  = (g_bgm.arp_env  * td->arp_dec)  >> 8;
        g_bgm.bass_env = (g_bgm.bass_env * td->bass_dec) >> 8;

        if (g_bgm.lead_cut > 56) g_bgm.lead_cut -= 3;
        if (g_bgm.bass_cut > 44) g_bgm.bass_cut -= (td->bass_mode == BASS_ACID_303) ? 4 : 2;

        g_bgm.kick_env   = (g_bgm.kick_env   * 210) >> 8;
        g_bgm.kick_click = (g_bgm.kick_click * 96)  >> 8;
        if (g_bgm.kick_inc > 0x008C0000u) {
            g_bgm.kick_inc = (g_bgm.kick_inc * 212u) >> 8;
        }
        g_bgm.sidechain  = (g_bgm.sidechain  * 218) >> 8;

        g_bgm.snare_env  = (g_bgm.snare_env  * 184) >> 8;
        g_bgm.snare_body = (g_bgm.snare_body * 168) >> 8;
        if (g_bgm.snare_inc > 0x01C00000u) {
            g_bgm.snare_inc = (g_bgm.snare_inc * 234u) >> 8;
        }
        g_bgm.hat_env    = (g_bgm.hat_env    * 160) >> 8;

        if (g_bgm.scratch_env > 12) {
            ++g_bgm.scratch_t;
            g_bgm.scratch_env = (g_bgm.scratch_env * 218) >> 8;
            /* Iconic "wikka-wikka" zig-zag vinyl pitch bend */
            if ((g_bgm.scratch_t & 7) < 4) {
                g_bgm.scratch_inc += 0x01900000u;
            } else if (g_bgm.scratch_inc > 0x02600000u) {
                g_bgm.scratch_inc -= 0x01D00000u;
            }
        }
    }

    /* Ch 1: High-Energy Lead (3-Voice Rave Chord Stab / FSOL FM Acid / Anthem Supersaw) */
    if (g_bgm.lead_env > 12) {
        int32_t raw;
        g_bgm.lead_ph += g_bgm.lead_inc;
        if (td->lead_mode == LEAD_RAVE_STAB) {
            /* 3-note stacked minor/5th warehouse rave chord: root + perfect 5th + detuned octave */
            int32_t s1, s2, s3;
            g_bgm.lead_ph2 += g_bgm.lead_inc + (g_bgm.lead_inc >> 1);          /* +7 semitones (5th) */
            g_bgm.lead_ph3 += (g_bgm.lead_inc << 1) - (g_bgm.lead_inc >> 6);   /* detuned octave */
            s1 = (int32_t)(g_bgm.lead_ph  >> 24) - 128;
            s2 = (int32_t)(g_bgm.lead_ph2 >> 24) - 128;
            s3 = (((g_bgm.lead_ph3 >> 24) & 255u) < 96u) ? 96 : -96;
            raw = (((s1 + s2 + s3) * 85) >> 8);
            raw = (raw * g_bgm.lead_env) >> 7;
        } else if (td->lead_mode == LEAD_FM_ACID) {
            /* Aggressive FSOL / WipEout 2097 FM-overdrive cyber lead */
            int32_t mod_idx, car_idx, fm_s, saw_s;
            g_bgm.lead_ph2 += (g_bgm.lead_inc << 1) + (g_bgm.lead_inc >> 2);
            mod_idx = (g_sin_lut[g_bgm.lead_ph2 >> 24] * 3) >> 3;
            car_idx = ((int32_t)(g_bgm.lead_ph >> 24) + mod_idx) & 255;
            fm_s = g_sin_lut[car_idx];
            saw_s = ((int32_t)(g_bgm.lead_ph >> 24) - 128) << 1;
            raw = (((fm_s + saw_s) >> 1) * g_bgm.lead_env) >> 8;
        } else {
            /* Wide detuned 2000s anthem supersaw (3 oscillators) */
            int32_t s1, s2, s3;
            g_bgm.lead_ph2 += g_bgm.lead_inc + (g_bgm.lead_inc >> 7);
            g_bgm.lead_ph3 += g_bgm.lead_inc - (g_bgm.lead_inc >> 7);
            s1 = (int32_t)(g_bgm.lead_ph  >> 24) - 128;
            s2 = (int32_t)(g_bgm.lead_ph2 >> 24) - 128;
            s3 = (int32_t)(g_bgm.lead_ph3 >> 24) - 128;
            raw = (((s1 + s2 + s3) * 85) >> 8);
            raw = (raw * g_bgm.lead_env) >> 7;
        }
        g_bgm.lead_lp += ((raw - g_bgm.lead_lp) * g_bgm.lead_cut) >> 8;
        synth_bus += sat_drive(g_bgm.lead_lp, (td->drive > 1u) ? 1u : 0u);
    }

    /* Ch 2: Driving 16th-Note Acid/Tech Pulse Arp */
    if (g_bgm.arp_env > 12) {
        int32_t p;
        g_bgm.arp_ph += g_bgm.arp_inc;
        p = (((g_bgm.arp_ph >> 24) & 255u) < 76u) ? 160 : -160;
        synth_bus += (p * g_bgm.arp_env) >> 8;
    }

    /* Ch 3: Overdriven Electro-Funk / Acid 303 / Reese DnB Bass */
    if (g_bgm.bass_env > 12) {
        int32_t raw, fb, hp;
        g_bgm.bass_ph += g_bgm.bass_inc;
        if (td->bass_mode == BASS_ACID_303) {
            int32_t saw = (int32_t)(g_bgm.bass_ph >> 24) - 128;
            raw = (saw * g_bgm.bass_env) >> 7;
        } else if (td->bass_mode == BASS_REESE_DNB) {
            int32_t s1, s2, sub;
            g_bgm.bass_ph2 += g_bgm.bass_inc + (g_bgm.bass_inc >> 6);
            s1 = (int32_t)(g_bgm.bass_ph  >> 24) - 128;
            s2 = (int32_t)(g_bgm.bass_ph2 >> 24) - 128;
            sub = g_sin_lut[(g_bgm.bass_ph >> 25) & 255u] >> 1;
            raw = (((s1 + s2 + sub) >> 1) * g_bgm.bass_env) >> 7;
        } else {
            /* Punchy saturated SSX octave slap-funk bass */
            int32_t sub = g_sin_lut[g_bgm.bass_ph >> 24];
            int32_t saw = ((int32_t)((g_bgm.bass_ph << 1) >> 24) - 128) << 1;
            raw = (((sub * 2 + saw) >> 1) * g_bgm.bass_env) >> 8;
        }
        /* Resonant 2-state LPF + integer saturation drive */
        fb = (g_bgm.bass_bp * (int32_t)td->bass_res) >> 8;
        hp = raw - g_bgm.bass_lp - fb;
        g_bgm.bass_bp += (hp * g_bgm.bass_cut) >> 8;
        if (g_bgm.bass_bp > 16384) g_bgm.bass_bp = 16384;
        if (g_bgm.bass_bp < -16384) g_bgm.bass_bp = -16384;
        g_bgm.bass_lp += (g_bgm.bass_bp * g_bgm.bass_cut) >> 8;
        if (g_bgm.bass_lp > 16384) g_bgm.bass_lp = 16384;
        if (g_bgm.bass_lp < -16384) g_bgm.bass_lp = -16384;
        synth_bus += sat_drive(g_bgm.bass_lp, td->drive);
    }

    /* Sidechain pump: kick cleanly ducks the synth bus so the breakbeat SLAMS! */
    sc_gain = 256 - g_bgm.sidechain;
    if (sc_gain < 88) sc_gain = 88;
    synth_bus = (synth_bus * sc_gain) >> 8;

    /* Ch 4a: Slammed 909/Breakbeat Kick + Transient Click */
    if (g_bgm.kick_env > 12) {
        int32_t k;
        g_bgm.kick_ph += g_bgm.kick_inc;
        k = (g_sin_lut[g_bgm.kick_ph >> 24] * g_bgm.kick_env) >> 8;
        if (g_bgm.kick_click > 16) {
            k += (g_bgm.kick_ph & 0x80000000u) ? g_bgm.kick_click : -g_bgm.kick_click;
        }
        drum_bus += sat_drive(k, 1u);
    }

    /* Ch 4b: Cracking Breakbeat Snare Body (270->150 Hz) */
    if (g_bgm.snare_body > 12) {
        g_bgm.snare_ph += g_bgm.snare_inc;
        drum_bus += (g_sin_lut[g_bgm.snare_ph >> 24] * g_bgm.snare_body) >> 8;
    }

    /* Ch 4c: Crisp Snare Wire, Metallic Hi-Hats & Mix Master Mike Vinyl Scratch Chop */
    if (g_bgm.snare_env > 12 || g_bgm.hat_env > 12 || g_bgm.scratch_env > 12) {
        uint32_t bit = ((g_bgm.lfsr >> 0) ^ (g_bgm.lfsr >> 2) ^
                        (g_bgm.lfsr >> 3) ^ (g_bgm.lfsr >> 5)) & 1u;
        int32_t n = (g_bgm.lfsr & 1u) ? 1 : -1;
        int32_t hp_n = n - g_bgm.prev_noise;
        g_bgm.prev_noise = n;
        g_bgm.lfsr = (g_bgm.lfsr >> 1) | (bit << 15);
        if (g_bgm.snare_env > 12) {
            drum_bus += (n * g_bgm.snare_env) + ((hp_n * g_bgm.snare_env) >> 1);
        }
        if (g_bgm.hat_env > 12) {
            drum_bus += (hp_n * g_bgm.hat_env) >> 1;
        }
        if (g_bgm.scratch_env > 12) {
            int32_t sc_saw, sc_gate;
            g_bgm.scratch_ph += g_bgm.scratch_inc;
            sc_saw = (int32_t)(g_bgm.scratch_ph >> 24) - 128;
            /* Rapid crossfader chop gate ("chicka-wikka!") */
            sc_gate = ((g_bgm.scratch_t & 3) == 3) ? 64 : 256;
            drum_bus += ((((sc_saw * 3 + hp_n * 32) * g_bgm.scratch_env) >> 9) * sc_gate) >> 8;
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

/* Crisp cyber-electro SFX level (10200 peak vs ~15500 high-octane BGM so music stays front & punchy) */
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
        buf[i] = (int16_t)(sample * 10200.0f);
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
    *ph += (960.0f + 480.0f * nt) / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_sine(*ph) * expf(-nt * 7.5f) * 0.50f;
}

static void gen_menu_confirm(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = (nt < 0.42f) ? 659.25f : 987.77f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.7f + osc_triangle(*ph * 2.0f) * 0.3f) * expf(-nt * 4.5f) * 0.54f;
}

static void gen_countdown_tick(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    *ph += 660.0f / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.75f + osc_triangle(*ph * 2.0f) * 0.25f) * expf(-nt * 6.0f) * 0.58f;
}

static void gen_countdown_go(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = (nt < 0.28f) ? 880.0f : 1318.5f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.65f + osc_triangle(*ph) * 0.35f) * (1.0f - nt * 0.75f) * 0.65f;
}

static void gen_hit_bump(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t;
    float freq = 210.0f * expf(-nt * 2.8f) + 55.0f;
    float n = ((float)(step_noise(l) & 255u) / 128.0f) - 1.0f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.78f + n * 0.22f) * expf(-nt * 7.0f) * 0.70f;
}

static void gen_dash(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t;
    float n = ((float)(step_noise(l) & 255u) / 128.0f) - 1.0f;
    *ph += (420.0f + 860.0f * nt) / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.55f + n * 0.30f) * expf(-nt * 4.5f) * 0.54f;
}

static void gen_pickup(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = (nt < 0.35f) ? 880.0f : ((nt < 0.70f) ? 1174.66f : 1567.98f);
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_sine(*ph) * (1.0f - nt * 0.65f) * 0.56f;
}

static void gen_fall_out(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t;
    float freq = 520.0f * powf(0.16f, nt);
    float n = ((float)(step_noise(l) & 255u) / 128.0f) - 1.0f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.75f + n * 0.20f * nt) * (1.0f - nt * 0.6f) * 0.66f;
}

static void gen_win_fanfare(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    static const float notes[4] = { 523.25f, 659.25f, 783.99f, 1046.50f };
    int idx = (int)(nt * 4.0f);
    float local;
    if (idx > 3) idx = 3;
    local = nt * 4.0f - (float)idx;
    *ph += notes[idx] / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.6f + osc_triangle(*ph) * 0.4f) * (1.0f - local * 0.4f) * 0.60f;
}

static void gen_laser_duel(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    float freq = 1650.0f * expf(-nt * 3.8f) + 220.0f;
    *ph += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(*ph) * 0.6f + osc_square(*ph) * 0.4f) * expf(-nt * 4.0f) * 0.54f;
}

static void gen_buzzer_fail(float t, float nt, float *ph, uint32_t *l, float *out) {
    (void)t; (void)l;
    *ph += 125.0f / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_triangle(*ph) * 0.65f + osc_square(*ph * 1.05f) * 0.35f) * (1.0f - nt * 0.5f) * 0.54f;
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

    /* Route 10 high-energy WipEout / SSX tracks via pitch bands on natural flow SFX */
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

    if (volume <= 0.001f) {
        return;
    }

    if (!is_flow_cue && g_sfx_cooldown[id] > 0) {
        return;
    }
    g_sfx_cooldown[id] = DCG_SFX_COOLDOWN_SMP;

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

/* Pure integer Q16.16/Q8 audio mixer + WipEout/SSX breakbeat synth (zero float, zero division) */
void audio_mixer_render(int16_t *out_mono, int frame_count) {
    int i, v;
    int active_cnt = 0;
    if (!out_mono || frame_count <= 0) return;

    if (!g_synth_ready) {
        memset(out_mono, 0, (size_t)frame_count * sizeof(int16_t));
        return;
    }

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
