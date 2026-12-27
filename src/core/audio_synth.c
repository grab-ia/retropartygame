#include "core/audio_synth.h"
#include "core/math3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DCG_ACTIVE_SFX_CAP   4
#define DCG_SFX_COOLDOWN_SMP 1320  /* ~60 ms anti-spam gate for 8-player chaos */
#define BGM_SMP_VOICES       8     /* Dedicated 8-voice polyphonic studio sampler for BGM */
#define BGM_DELAY_MASK       8191  /* 8192-sample (371 ms) tempo-synced dub delay ring */

/* Drum & FX bit flags for 64-step breakbeat / turntablism patterns (4 sections = 256 steps/track) */
#define DR_KICK    0x01u  /* Hard 909 / Amen Breakbeat Kick */
#define DR_CH      0x02u  /* Roland 909 6-osc metallic closed hi-hat */
#define DR_SNARE   0x04u  /* Layered Amen snare / 909 multi-clap */
#define DR_OH      0x08u  /* Shimmering 909 open hi-hat / ride */
#define DR_GHOST   0x10u  /* Syncopated Amen ghost snare / rim roll */
#define DR_SCRATCH 0x20u  /* Mix Master Mike vinyl turntable scratch (WIKKA / ZING) */
#define DR_PERC    0x40u  /* Funky breakbeat conga / industrial tom hit */
#define DR_VOCAL   0x80u  /* Formant-filtered electronic vocal stab ("HEY/AHH!") */

typedef enum bgm_smp_id_t {
    SMP_KICK_PUNCH = 0,  /* Hard 3-layer WipEout 909 kick */
    SMP_KICK_BREAK,      /* Tight crunchy Amen/SSX breakbeat kick */
    SMP_SNARE_AMEN,      /* Classic layered Amen Break snare */
    SMP_SNARE_CLAP,      /* Warehouse 909 snare + 3-tap handclap */
    SMP_GHOST_RIM,       /* Crisp breakbeat ghost snare / rim tick */
    SMP_HAT_CLOSED,      /* Roland 909 6-oscillator metallic closed hat */
    SMP_HAT_OPEN,        /* Roland 909 6-oscillator shimmering open hat */
    SMP_CRASH_RIDE,      /* Explosive section-drop crash cymbal */
    SMP_SCRATCH_WIKKA,   /* Mix Master Mike "WIKKA-WIKKA" double vinyl scratch */
    SMP_SCRATCH_ZING,    /* Turntable "CHICKA-ZING" rewind scratch chop */
    SMP_STAB_RAVE,       /* Minor-9th 5-osc warehouse rave chord stab (root C4) */
    SMP_STAB_HOOVER,     /* WipEout 2097 / Alpha Juno Hoover power stab (root C4) */
    SMP_STAB_BRASS,      /* SSX Tricky funky synth-brass / clav stab (root C4) */
    SMP_VOCAL_CHOP,      /* Dual-formant electronic vocal chop ("HEY/AHH", root C4) */
    SMP_PERC_BREAK,      /* Punchy breakbeat conga / metallic tom */
    SMP_RISER_SWEEP,     /* Adrenaline buildup riser sweep */
    SMP_COUNT
} bgm_smp_id_t;

typedef struct synth_pcm_t {
    int16_t *samples;
    int      length;
} synth_pcm_t;

typedef struct synth_voice_t {
    bool         active;
    int          id;       /* dcg_sfx_id_t or bgm_smp_id_t */
    uint32_t     pos_fp;   /* Q16.16 sample cursor */
    uint32_t     step_fp;  /* Q16.16 pitch step (65536 = 1.0x) */
    int32_t      vol_q8;   /* Q8 volume gain (256 = 1.0f) */
    bool         send_dly; /* Route sample into tempo-synced dub delay bus */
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
    LEAD_RAVE_STAB = 0, /* Pitched Minor-9th rave chord sampler + detuned synth layer */
    LEAD_FM_ACID,       /* Pitched Hoover stab + metallic FSOL / WipEout 2097 FM lead */
    LEAD_FUNK_BRASS     /* Pitched SSX funky synth-brass stab + bright supersaw lead */
} bgm_lead_mode_t;

typedef struct bgm_state_t {
    bgm_track_id_t track;
    int            step;
    int32_t        step_samples_rem;
    int32_t        env_div;
    uint32_t       loop_count;
    uint32_t       lfo_phase;

    /* Dedicated 5-voice polyphonic studio sampler for drums, scratches, vocal & chord stabs */
    synth_voice_t  smp_v[BGM_SMP_VOICES];
    uint8_t        scratch_alt;

    /* Live Ch A: Harmonic Lead / Supersaw / FM Acid counter-riff */
    uint32_t       lead_ph;
    uint32_t       lead_ph2;
    uint32_t       lead_inc;
    int32_t        lead_env;
    int32_t        lead_lp;
    int32_t        lead_cut;

    /* Live Ch B: Filtered 16th-Note Resonant Acid Pluck / Counter-Arp */
    uint32_t       arp_ph;
    uint32_t       arp_inc;
    int32_t        arp_env;
    int32_t        arp_lp;
    int32_t        arp_cut;

    /* Live Ch C: Overdriven TB-303 Acid / Reese DnB / Slap-Funk Bass */
    uint32_t       bass_ph;
    uint32_t       bass_ph2;
    uint32_t       bass_inc;
    int32_t        bass_env;
    int32_t        bass_lp;
    int32_t        bass_bp;
    int32_t        bass_cut;

    /* Sidechain pump envelope driven by studio kick */
    int32_t        sidechain;

    /* Tempo-synced 3/16th-note dub delay write index + darkening filter */
    int32_t        delay_wr;
    int32_t        delay_lp;
} bgm_state_t;

static synth_pcm_t   g_sfx[SFX_COUNT];
static synth_pcm_t   g_smp[SMP_COUNT];
static synth_voice_t g_voices[DCG_AUDIO_MAX_VOICES];
static int32_t       g_sfx_cooldown[SFX_COUNT];
static bgm_state_t   g_bgm;
static int16_t       g_sin_lut[256];      /* -256..+256 */
static uint32_t      g_note_step_q16[48]; /* Q16.16 sampler pitch ratio relative to C4 (idx 24) */
static int16_t       g_delay_buf[BGM_DELAY_MASK + 1]; /* 16 KB static dub delay ring */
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
    int32_t         step_samples;    /* 16th-note length at 22050 Hz (152-180 BPM!) */
    bgm_bass_mode_t bass_mode;
    bgm_lead_mode_t lead_mode;
    bgm_smp_id_t    kick_smp;        /* Studio kick flavor */
    bgm_smp_id_t    snare_smp;       /* Studio snare/clap flavor */
    bgm_smp_id_t    stab_smp;        /* Signature chord/brass/hoover stab sample */
    uint8_t         sidechain_depth; /* 0..180: kick sidechain pump depth */
    uint8_t         bass_res;        /* 0..176: TB-303 resonance */
    uint8_t         drive;           /* 1..3: analog saturation drive */
    uint8_t         delay_fb;        /* 64..128: dub delay feedback (/256) */
    int16_t         lead_peak;
    int16_t         arp_peak;
    int16_t         bass_peak;
    int16_t         lead_dec;
    int16_t         arp_dec;
    int16_t         bass_dec;
    int8_t          lead[BGM_LEN];   /* Main chord-stab + synth hook */
    int8_t          arp[BGM_LEN];    /* Driving 16th-note filtered acid counter-arp */
    int8_t          bass[BGM_LEN];   /* Overdriven bassline */
    uint8_t         drums[BGM_LEN];  /* Multi-layer breakbeat + scratch + perc + vocal */
} bgm_track_def_t;

/* Compact drum/fx pattern macros */
#define K   (DR_KICK)
#define KH  (DR_KICK | DR_CH)
#define KO  (DR_KICK | DR_OH)
#define KP  (DR_KICK | DR_PERC)
#define KV  (DR_KICK | DR_VOCAL)
#define H   (DR_CH)
#define O   (DR_OH)
#define P   (DR_PERC | DR_CH)
#define V   (DR_VOCAL)
#define S   (DR_SNARE | DR_CH)
#define SO  (DR_SNARE | DR_OH)
#define KS  (DR_KICK | DR_SNARE | DR_CH)
#define KSO (DR_KICK | DR_SNARE | DR_OH)
#define G   (DR_GHOST | DR_CH)
#define GP  (DR_GHOST | DR_PERC)
#define X   (DR_SCRATCH)
#define KX  (DR_KICK | DR_SCRATCH)
#define SX  (DR_SNARE | DR_SCRATCH)

/* 10 Full-Throttle WipEout 2097 / SSX Tricky Studio-Sampled Tracks (152-180 BPM + exact 125.0 BPM Double-Time)
 * Each track cycles through 4 distinct 4-bar arrangement sections (256 steps total:
 * Main Groove -> Scratch/Vocal Hype -> Breakdown+Snare Roll+Riser -> Crash Climax Overdrive!)
 * Note index: 0=C2, 12=C3, 24=C4, 36=C5, 47=B5 ; -1=REST, -2=HOLD */
static const bgm_track_def_t BGM_TRACKS[BGM_TRACK_COUNT] = {
    /* 0: BGM_TRACK_MENU — SSX Tricky Big-Beat Turntablism (152 BPM, E minor — Mix Master Mike / Rasmus) */
    {
        2176, BASS_FUNK_SLAP, LEAD_FUNK_BRASS,
        SMP_KICK_BREAK, SMP_SNARE_AMEN, SMP_STAB_BRASS,
        148, 126, 2, 102,
        3600, 1850, 5000, 226, 194, 232,
        {
            28,-1,28,31, -1,35,33,31,  28,-1,31,35, 38,-1,35,31,
            28,31,35,-1, 38,-1,35,31,  33,-1,31,28, 26,-1,31,-1,
            40,-1,40,38, -1,35,38,40,  43,-1,40,38, 35,-1,33,31,
            31,33,35,38, 40,-1,38,35,  31,-1,35,38, 40,-1,43,-1
        },
        {
            28,31,35,40, 28,35,38,35,  28,31,35,38, 40,38,35,31,
            26,31,33,38, 26,33,35,33,  24,28,31,35, 38,35,31,28,
            40,35,31,35, 40,38,35,31,  43,40,38,35, 38,35,31,28,
            31,35,38,40, 33,35,38,43,  28,31,35,38, 40,43,40,35
        },
        {
             4, 4,16, 4,  7,16, 4, 7,   4, 4,16, 7, 11,14,16,11,
             4, 4,16, 4,  7,19, 7, 4,   2,14, 2, 4,  7,11,14,16,
             0, 0,12, 0,  4,16, 4, 7,   7, 7,19, 7,  9,21, 9, 7,
             4, 4,16, 7,  9, 9,21,11,   2, 4, 7,11, 16,14,11, 7
        },
        {
            /* Driving 152 BPM 4-beat Funky Breakbeat + frequent Mix Master Mike scratches & vocal chops */
            KH,H,KO,G,  KS,H,P,K,   KH,G,KO,H,  KS,H,X,G,
            KV,H,KO,G,  KS,H,O,K,   KX,G,KP,G,  KS,G,SX,O,
            KH,H,KO,G,  KS,H,P,K,   KV,G,KO,H,  KS,H,X,G,
            KH,P,K,G,   KS,G,K,S,   KX,V,KP,G,  KS,G,S,SX
        }
    },

    /* 1: BGM_TRACK_BOARD_TROPICAL (NEO-PALM BAY) — SSX Alpine Speed Breakbeat (156 BPM, F minor — John Morgan / Rasmus) */
    {
        2120, BASS_FUNK_SLAP, LEAD_RAVE_STAB,
        SMP_KICK_PUNCH, SMP_SNARE_CLAP, SMP_STAB_RAVE,
        154, 118, 2, 108,
        3650, 1900, 4950, 228, 196, 232,
        {
            29,-1,32,36, -1,34,32,29,  36,-1,39,36, 34,-1,32,29,
            41,-1,39,36, -1,34,36,39,  41,-1,44,41, 39,-1,36,32,
            29,32,36,39, 41,-1,39,36,  34,36,39,-1, 41,-1,44,41,
            39,36,34,32, 36,-1,39,41,  44,-1,41,39, 36,-1,41,-1
        },
        {
            29,36,39,36, 29,36,41,36,  34,41,39,36, 34,39,36,32,
            32,39,41,39, 32,39,44,39,  29,36,32,36, 39,41,44,41,
            29,36,39,41, 32,39,41,44,  34,41,44,41, 36,41,39,36,
            32,36,39,41, 34,39,41,44,  36,39,41,44, 41,39,36,32
        },
        {
             5, 5,17, 5,  8,17, 5, 8,  10,10,22,10, 12,20,17,12,
             8, 8,20, 8, 10,22,10, 8,   5, 5,17, 8, 12,15,17,20,
             5,17, 5,17,  8,20, 8,20,  10,22,10,22, 12,24,15,20,
             8,20,10,22, 12,24,10,22,   8,20,12,17,  5, 8,12,17
        },
        {
            KH,H,O,K,   KS,H,O,G,   KH,P,KO,H,  KS,H,O,X,
            KV,H,O,K,   KS,H,P,G,   KH,H,KO,G,  KS,G,SX,O,
            KH,H,O,K,   KS,H,O,G,   KV,P,KO,H,  KS,H,O,X,
            KH,P,K,H,   KS,G,O,K,   KX,G,KP,S,  KS,G,S,SX
        }
    },

    /* 2: BGM_TRACK_BOARD_VOLCANO (FORGE REACTOR) — WipEout 2097 Explosive Acid Breakbeat (162 BPM, D minor — FSOL) */
    {
        2042, BASS_ACID_303, LEAD_FM_ACID,
        SMP_KICK_PUNCH, SMP_SNARE_AMEN, SMP_STAB_HOOVER,
        148, 168, 3, 114,
        3750, 1950, 5200, 224, 192, 236,
        {
            26,26,-1,29, 33,-1,32,29,  26,-1,29,33, 34,-1,33,29,
            26,29,33,-1, 38,-1,36,34,  33,-1,31,29, 26,-1,29,33,
            38,-1,38,36, 34,-1,33,31,  34,36,38,-1, 37,-1,34,33,
            38,36,34,33, 31,29,26,29,  33,37,38,41, 38,-1,41,-1
        },
        {
            26,33,38,33, 26,34,38,34,  26,33,37,33, 26,29,33,38,
            26,33,38,41, 29,34,41,34,  31,34,38,34, 33,37,41,37,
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
            KH,H,KP,G,  KS,H,O,K,   KH,K,G,K,   KS,H,GP,O,
            KV,H,K,G,   KS,G,O,K,   KH,G,KP,S,  KS,G,S,SO,
            KH,H,K,G,   KS,H,O,K,   KV,K,G,K,   KS,H,X,O,
            KH,G,KP,G,  KS,G,K,S,   KH,S,K,S,   GP,S,S,KSO
        }
    },

    /* 3: BGM_TRACK_BOARD_COSMIC (ORBITAL GRID) — WipEout 3 Hyper-Trance / Tech-Step (166 BPM, E minor) */
    {
        1992, BASS_REESE_DNB, LEAD_RAVE_STAB,
        SMP_KICK_PUNCH, SMP_SNARE_CLAP, SMP_STAB_RAVE,
        156, 136, 2, 120,
        3700, 2050, 5050, 230, 202, 240,
        {
            40,-1,40,35, 38,-1,40,43,  40,-1,38,35, 31,-1,35,38,
            36,-1,36,31, 35,-1,36,40,  38,-1,35,31, 33,-1,35,38,
            40,43,47,-1, 45,43,40,38,  40,-1,43,47, 45,-1,43,40,
            36,38,40,43, 45,-1,43,40,  38,-1,39,40, 43,-1,47,-1
        },
        {
            28,35,40,43, 28,35,43,40,  28,35,40,38, 35,31,28,35,
            24,31,36,40, 24,31,40,36,  26,31,38,43, 26,33,38,35,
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
            /* Relentless 166 BPM 4-on-the-floor WipEout 3 Hyper-Trance */
            KH,H,O,H,   KS,H,O,H,   KH,H,O,P,   KS,H,O,G,
            KV,H,O,H,   KS,H,O,H,   KH,G,O,K,   KS,G,S,O,
            KH,H,O,H,   KS,H,O,P,   KV,H,O,H,   KS,H,O,G,
            KH,H,O,K,   KS,G,O,K,   KH,G,S,G,   KS,S,O,SO
        }
    },

    /* 4: BGM_TRACK_CYBER_ACTION — WipEout 2097 Full-Throttle Neuro/Jungle DnB (178 BPM, G minor) */
    {
        1858, BASS_REESE_DNB, LEAD_FM_ACID,
        SMP_KICK_BREAK, SMP_SNARE_AMEN, SMP_STAB_HOOVER,
        142, 148, 3, 118,
        3850, 2000, 5300, 218, 192, 246,
        {
            31,-1,34,38, -1,37,34,31,  38,-1,34,31, 34,-1,38,43,
            34,-1,38,41, -1,43,41,38,  36,-1,38,34, 31,-1,34,38,
            43,-1,41,38, 43,-1,41,38,  36,38,41,-1, 43,-1,46,43,
            43,41,38,37, 34,31,34,38,  41,38,34,38, 43,-1,46,-1
        },
        {
            31,38,43,38, 31,34,38,34,  31,38,43,46, 43,38,34,31,
            34,41,46,41, 34,38,41,38,  36,41,43,41, 31,34,38,43,
            43,38,34,38, 43,41,38,34,  36,38,41,43, 41,38,36,34,
            43,41,38,34, 31,34,38,41,  43,38,34,31, 34,38,43,46
        },
        {
             7,-2,19, 7, 10,-2, 7,10,   7,-2,19,10, 12,-2,10, 7,
             3,-2,15, 3,  5,-2, 3, 5,   7,-2,19, 5,  7,-2,10,12,
             7,-2,19,10, 14,-2,12,10,   8,-2,20, 7,  5,-2, 7,10,
             3,-2, 5,-2,  7,-2,10,-2,  12,14,10, 7, 14,-2, 7,10
        },
        {
            /* Blistering 178 BPM Full-Velocity Amen Jungle Breakbeat */
            KH,H,O,G,   S,G,O,K,    P,G,KO,H,   S,G,O,G,
            KV,H,O,G,   S,G,O,K,    H,K,GP,S,   S,G,S,SO,
            KH,H,O,G,   S,G,O,K,    V,G,KO,H,   S,G,X,G,
            KH,G,O,K,   S,G,K,G,    K,S,GP,K,   S,G,S,KSO
        }
    },

    /* 5: BGM_TRACK_RABBIDS_FUNK — Mix Master Mike Scratch Battle Big Beat (154 BPM, C minor — SSX Tricky) */
    {
        2148, BASS_FUNK_SLAP, LEAD_FUNK_BRASS,
        SMP_KICK_BREAK, SMP_SNARE_AMEN, SMP_STAB_BRASS,
        152, 138, 2, 104,
        3750, 1900, 5150, 224, 194, 232,
        {
            36,-1,39,42, -1,39,36,34,  36,-1,31,34, 36,-1,39,43,
            36,-1,39,41, 43,-1,41,39,  36,-1,34,31, 36,-1,39,-1,
            48,-1,46,43, -1,41,39,41,  43,-1,46,43, 41,-1,39,36,
            43,41,39,36, 34,31,34,36,  39,41,43,46, 48,-1,43,-1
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
            /* Non-stop 154 BPM SSX Scratch Battle + Funky Drummer Breakbeat */
            KH,H,O,K,   KS,H,X,K,   KH,P,K,X,   KS,H,O,G,
            KV,H,O,K,   KS,G,X,K,   KX,H,KP,G,  KS,X,SX,O,
            KH,H,O,K,   KS,H,X,K,   KV,G,K,X,   KS,H,O,P,
            KH,G,KP,K,  KS,G,X,K,   KX,X,K,S,   KS,G,SX,SO
        }
    },

    /* 6: BGM_TRACK_DISCO_FEVER — SSX Double-Time Electro-Funk Rave (EXACT 125.0 BPM = 2646 smp/step for mg_rhythm_bwaah!) */
    {
        2646, BASS_FUNK_SLAP, LEAD_FUNK_BRASS,
        SMP_KICK_PUNCH, SMP_SNARE_CLAP, SMP_STAB_RAVE,
        160, 130, 2, 108,
        3750, 1950, 5150, 224, 196, 230,
        {
            33,36,40,36, 45,-1,43,40,  38,40,43,40, 38,36,33,36,
            31,33,36,38, 40,-1,38,36,  35,38,40,38, 36,33,31,33,
            45,43,40,43, 45,-1,48,45,  43,40,38,40, 43,45,48,45,
            38,40,43,40, 36,38,40,36,  33,36,40,43, 45,43,40,45
        },
        {
            33,40,45,40, 33,36,40,45,  36,43,45,43, 38,45,40,36,
            31,38,43,38, 31,35,38,43,  33,40,43,40, 35,40,38,33,
            45,40,36,40, 43,40,38,40,  45,43,40,36, 40,43,45,48,
            38,43,40,36, 36,40,38,33,  33,36,40,43, 45,43,40,36
        },
        {
             9,21, 9,21, 12,21, 9,12,   9,21,12,21, 16,14,12, 9,
             7,19, 7,19, 11,19, 7,11,   7,19,11,19, 14,12,11, 7,
             5,17, 5,17,  9,21, 5, 9,   7,19, 7,19, 11,14,19,14,
             9,21, 7,19,  5,17, 7,19,   4,16, 7,19,  9,12,21, 9
        },
        {
            /* Locked exact 0.480s beat (steps 0,4,8,12) with double-time 16th funk drive + scratches */
            KH,G,KO,P,  KS,H,KO,G,  KH,P,KO,G,  KS,H,O,X,
            KV,G,KO,P,  KS,H,KO,G,  KX,P,KO,G,  KS,G,SX,O,
            KH,G,KO,P,  KS,H,KO,G,  KV,P,KO,G,  KS,H,O,X,
            KH,P,KO,K,  KS,G,KO,K,  KX,G,KO,S,  KS,G,S,SX
        }
    },

    /* 7: BGM_TRACK_VOLCANO_BRAWL — FSOL / Prodigy Hard Industrial Rave (172 BPM, C# minor) */
    {
        1923, BASS_ACID_303, LEAD_FM_ACID,
        SMP_KICK_PUNCH, SMP_SNARE_AMEN, SMP_STAB_HOOVER,
        152, 174, 3, 118,
        3900, 2000, 5400, 220, 190, 238,
        {
            25,25,-1,28, 32,-1,31,28,  25,28,32,-1, 37,-1,35,32,
            25,28,32,-1, 37,-1,35,32,  31,-1,28,25, 32,-1,31,28,
            37,-1,37,35, 32,-1,31,28,  32,35,37,-1, 40,-1,37,35,
            37,35,32,31, 28,25,28,32,  35,37,40,44, 40,-1,44,-1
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
            /* Brutal 172 BPM FSOL / Prodigy 4-beat industrial breakbeat */
            KH,H,KP,G,  KS,G,O,K,   KH,G,K,H,   KS,G,O,K,
            KV,H,K,G,   KS,G,O,K,   KH,K,S,GP,  KS,G,S,SO,
            KH,H,KP,G,  KS,G,O,K,   KV,G,K,X,   KS,G,O,K,
            KH,G,K,K,   KS,G,K,S,   KSO,G,K,S,  KS,S,SO,SX
        }
    },

    /* 8: BGM_TRACK_CRYSTAL_STAR — Hyper-Speed Liquid DnB / SSX Turbo (180 BPM, A minor) */
    {
        1838, BASS_REESE_DNB, LEAD_RAVE_STAB,
        SMP_KICK_BREAK, SMP_SNARE_AMEN, SMP_STAB_RAVE,
        144, 128, 2, 122,
        3750, 2050, 5150, 228, 200, 244,
        {
            33,-1,36,40, -1,43,40,36,  38,-1,40,43, 45,-1,43,40,
            36,-1,40,43, -1,45,43,40,  38,-1,36,33, 31,-1,33,36,
            45,-1,43,40, 45,-1,48,45,  43,-1,40,38, 40,-1,43,45,
            43,40,38,36, 33,36,40,43,  45,43,40,43, 45,-1,48,-1
        },
        {
            33,40,45,40, 33,36,40,45,  38,43,45,43, 38,40,45,43,
            36,40,43,40, 36,43,48,43,  31,38,43,38, 31,35,38,43,
            45,40,36,40, 45,43,40,36,  43,38,35,38, 43,40,38,35,
            36,40,43,45, 38,40,43,48,  33,36,40,45, 43,40,45,48
        },
        {
             9,-2,21, 9, 12,-2, 9,12,   5,-2,17, 5,  7,-2, 5, 7,
             0,-2,12, 0,  4,-2, 0, 4,   7,-2,19, 7, 11,-2, 7,11,
             9,-2,21,12, 16,-2,12, 9,   5,-2,17, 9,  7,-2,11,14,
             0,-2, 4,-2,  7,-2,11,-2,   9,-2,12,16, 21,-2,16,12
        },
        {
            /* Blazing 180 BPM Liquid Amen Breakbeat + euphoric vocal chops */
            KH,H,O,G,   S,G,O,K,    P,G,KO,H,   S,G,O,G,
            KV,H,O,G,   S,G,O,K,    H,K,GP,H,   S,G,S,SO,
            KH,H,O,G,   S,G,O,K,    V,G,KO,H,   S,G,O,X,
            KH,G,O,K,   S,G,K,G,    K,S,GP,K,   S,G,S,KSO
        }
    },

    /* 9: BGM_TRACK_VICTORY — Stadium Big-Beat Champion Anthem (160 BPM, C major / Mixolydian) */
    {
        2067, BASS_FUNK_SLAP, LEAD_FUNK_BRASS,
        SMP_KICK_PUNCH, SMP_SNARE_CLAP, SMP_STAB_BRASS,
        150, 120, 2, 112,
        3850, 1950, 5100, 230, 198, 232,
        {
            36,-1,40,43, -1,48,43,40,  45,-1,43,40, 43,-1,48,-1,
            43,-1,45,48, -1,45,43,40,  38,-1,40,43, 40,-1,36,-1,
            48,-1,48,45, 43,-1,45,48,  46,-1,45,43, 45,-1,48,-1,
            48,45,43,40, 43,45,48,43,  45,43,40,43, 48,-1,48,-1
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
            KH,H,O,K,   KS,H,O,K,   KH,P,O,K,   KS,H,O,X,
            KV,H,O,K,   KS,G,O,K,   KH,X,KP,G,  KS,G,SX,O,
            KH,H,O,K,   KS,H,O,K,   KV,P,O,K,   KS,H,O,X,
            KH,G,K,K,   KS,G,O,K,   KX,G,KP,S,  KS,G,SX,KSO
        }
    }
};

#undef K
#undef KH
#undef KO
#undef KP
#undef KV
#undef H
#undef O
#undef P
#undef V
#undef S
#undef SO
#undef KS
#undef KSO
#undef G
#undef GP
#undef X
#undef KX
#undef SX

static void bgm_spawn_sample(bgm_smp_id_t id, int32_t vol_q8, uint32_t step_fp, bool send_dly) {
    int i;
    int slot = 0;
    uint32_t oldest = 0u;
    if (id < 0 || id >= SMP_COUNT || !g_smp[id].samples) return;

    for (i = 0; i < BGM_SMP_VOICES; ++i) {
        if (!g_bgm.smp_v[i].active) {
            slot = i;
            break;
        }
        if (g_bgm.smp_v[i].pos_fp >= oldest) {
            oldest = g_bgm.smp_v[i].pos_fp;
            slot = i;
        }
    }
    g_bgm.smp_v[slot].active   = true;
    g_bgm.smp_v[slot].id       = (int)id;
    g_bgm.smp_v[slot].pos_fp   = 0u;
    g_bgm.smp_v[slot].step_fp  = step_fp;
    g_bgm.smp_v[slot].vol_q8   = vol_q8;
    g_bgm.smp_v[slot].send_dly = send_dly;
}

static void bgm_reset(bgm_track_id_t track) {
    if (track < 0 || track >= BGM_TRACK_COUNT) track = BGM_TRACK_MENU;
    memset(&g_bgm, 0, sizeof(g_bgm));
    memset(g_delay_buf, 0, sizeof(g_delay_buf));
    g_bgm.track = track;
    g_bgm.step = 0;
    g_bgm.step_samples_rem = 0;
    g_bgm.lead_cut = 164;
    g_bgm.arp_cut  = 138;
    g_bgm.bass_cut = 148;
}

/* 4-Section 256-Step Arrangement Sequencer:
 *   Section 0: Full Groove & Main Riff
 *   Section 1: Hype Layer (+16th Acid Counter-Arp + Extra Scratches & Vocal Chops)
 *   Section 2: Breakdown (bars 1-2 filtered breakbeat) -> Snare Roll + Riser Sweep (bar 4)
 *   Section 3: Explosive Crash Drop & Max-Overdrive Climax! */
static void bgm_trigger_step(void) {
    const bgm_track_def_t *td = &BGM_TRACKS[g_bgm.track];
    int s = g_bgm.step;
    uint32_t sec = g_bgm.loop_count & 3u;
    int8_t n_lead = td->lead[s];
    int8_t n_arp  = td->arp[s];
    int8_t n_bass = td->bass[s];
    uint8_t dm    = td->drums[s];
    bool fill_bar = (s >= 48);
    bool is_breakdown = (sec == 2u && s < 32);
    bool is_buildup   = (sec == 2u && s >= 48);

    /* Section transitions: explosive crash on Climax drop, riser on buildup bar! */
    if (s == 0 && (sec == 3u || (sec == 0u && g_bgm.loop_count > 0u))) {
        bgm_spawn_sample(SMP_CRASH_RIDE, 195, 65536u, true);
    }
    if (sec == 2u && s == 52) {
        bgm_spawn_sample(SMP_RISER_SWEEP, 210, 65536u, true);
    }

    /* Section 2 Breakdown strips heavy kick for tension, then bar 4 builds rolling snare fill! */
    if (is_breakdown) {
        dm &= (uint8_t)(~DR_KICK);
        if ((s & 3) == 2) dm |= DR_GHOST;
    } else if (is_buildup) {
        dm |= DR_GHOST;
        if (s >= 56 && (s & 1) == 0) dm |= DR_SNARE;
        if (s == 62) dm |= DR_SCRATCH;
    } else if (sec == 1u || sec == 3u) {
        /* Hype / Climax sections add extra turnaround scratches and percussion drive */
        if (s == 30 || s == 62) dm |= DR_SCRATCH;
        if (sec == 3u && (s & 7) == 6) dm |= DR_PERC;
    }

    /* 1. Studio Drum & Turntablism Sampler Triggers */
    if (dm & DR_KICK) {
        bgm_spawn_sample(td->kick_smp, 248, 65536u, false);
        g_bgm.sidechain = (int32_t)td->sidechain_depth;
    }
    if (dm & DR_SNARE) {
        bgm_spawn_sample(td->snare_smp, (sec == 3u) ? 236 : 216, 65536u, false);
    } else if (dm & DR_GHOST) {
        bgm_spawn_sample(SMP_GHOST_RIM, 152, 65536u + (uint32_t)((s & 3) * 2048), false);
    }
    if (dm & DR_OH) {
        bgm_spawn_sample(SMP_HAT_OPEN, 148, 65536u, false);
    } else if (dm & DR_CH) {
        bgm_spawn_sample(SMP_HAT_CLOSED, ((s & 1) ? 102 : 138), 65536u, false);
    }
    if (dm & DR_PERC) {
        bgm_spawn_sample(SMP_PERC_BREAK, 150, 58000u + (uint32_t)((s & 3) * 5500), true);
    }
    if (dm & DR_SCRATCH) {
        bgm_smp_id_t sc_id = ((g_bgm.scratch_alt++ & 1u) == 0u) ? SMP_SCRATCH_WIKKA : SMP_SCRATCH_ZING;
        uint32_t sc_pitch = 62000u + (uint32_t)((s & 3) * 4200);
        bgm_spawn_sample(sc_id, 205, sc_pitch, true);
    }
    if ((dm & DR_VOCAL) && (sec == 1u || sec == 3u || s == 16)) {
        int v_note = (n_lead >= 12 && n_lead < 48) ? n_lead : 28;
        bgm_spawn_sample(SMP_VOCAL_CHOP, 175, g_note_step_q16[v_note], true);
    }

    /* 2. Pitched Studio Chord/Hoover/Brass Stab + Live Harmonic Lead */
    if (n_lead >= 0 && n_lead < 48) {
        int stab_n = n_lead;
        if (sec == 3u && stab_n + 12 < 48 && (s & 3) == 0) {
            /* Climax octave lift on downbeat stabs */
            stab_n += 12;
        }
        g_bgm.lead_inc = BGM_NOTE_INC_Q32[n_lead];
        g_bgm.lead_env = td->lead_peak + ((sec == 3u) ? 450 : 0);
        g_bgm.lead_cut = (is_breakdown ? 136 : (fill_bar || sec == 3u) ? 228 : 186) + ((s & 7) * 4);
        /* Trigger the rich studio chord/brass/hoover stab on accented steps! */
        if ((s & 3) == 0 || (s & 7) == 3 || (s & 15) == 6 || (s & 15) == 14) {
            bgm_spawn_sample(td->stab_smp, (sec == 3u) ? 188 : 164,
                             g_note_step_q16[stab_n], true);
        }
    } else if (n_lead == BGM_REST) {
        g_bgm.lead_env = (g_bgm.lead_env * 5) >> 3;
    }

    /* 3. Filtered 16th-Note Acid Counter-Arp (adds sparkling density in sections 1, 2, 3 & fills) */
    if (n_arp >= 0 && n_arp < 48 && (sec != 0u || (s & 1) == 0 || fill_bar)) {
        g_bgm.arp_inc = BGM_NOTE_INC_Q32[n_arp];
        g_bgm.arp_env = td->arp_peak + ((sec == 1u || sec == 3u) ? 350 : 0);
        g_bgm.arp_cut = (sec == 3u ? 204 : 158) + ((s & 7) * 7);
    } else if (n_arp == BGM_REST) {
        g_bgm.arp_env >>= 1;
    }

    /* 4. Screaming Overdriven Bassline */
    if (n_bass >= 0 && n_bass < 48) {
        g_bgm.bass_inc = BGM_NOTE_INC_Q32[n_bass];
        g_bgm.bass_env = is_breakdown ? ((td->bass_peak * 3) >> 2) : td->bass_peak;
        if (td->bass_mode == BASS_ACID_303) {
            int32_t sweep = 104 + ((s & 15) * 6) + (fill_bar ? 34 : 0) + ((sec == 3u) ? 24 : 0);
            g_bgm.bass_cut = (sweep > 230) ? 230 : sweep;
        } else if (td->bass_mode == BASS_REESE_DNB) {
            g_bgm.bass_cut = (sec == 3u || fill_bar) ? 182 : 148;
        } else {
            g_bgm.bass_cut = (sec == 3u || fill_bar) ? 196 : 164;
        }
    } else if (n_bass == BGM_REST) {
        g_bgm.bass_env = (g_bgm.bass_env * 5) >> 3;
    }

    g_bgm.step = (g_bgm.step + 1) & (BGM_LEN - 1);
    if (g_bgm.step == 0) {
        ++g_bgm.loop_count;
    }
    g_bgm.step_samples_rem = td->step_samples;
}

/* Fast integer soft-saturation overdrive */
static int32_t sat_drive(int32_t x, uint8_t amount) {
    if (amount == 0u) return x;
    x += (x * (int32_t)amount) >> 2;
    if (x > 6400) {
        x = 6400 + ((x - 6400) >> 2);
        if (x > 11200) x = 11200;
    } else if (x < -6400) {
        x = -6400 + ((x + 6400) >> 2);
        if (x < -11200) x = -11200;
    }
    return x;
}

/* Pure integer 8-channel Studio Sampler + Acid/Reese Synth + Tempo-Synced Dub Delay (0 float, 0 div) */
static int32_t bgm_render_sample(void) {
    const bgm_track_def_t *td = &BGM_TRACKS[g_bgm.track];
    int32_t synth_bus = 0;
    int32_t drum_bus  = 0;
    int32_t dly_send  = 0;
    int32_t sc_gain;
    int v;

    if (g_bgm.step_samples_rem <= 0) {
        bgm_trigger_step();
    }
    --g_bgm.step_samples_rem;

    /* Control-rate envelope & filter sweep (~345 Hz) */
    if (++g_bgm.env_div >= 64) {
        g_bgm.env_div = 0;
        g_bgm.lfo_phase += 9u;

        g_bgm.lead_env = (g_bgm.lead_env * td->lead_dec) >> 8;
        g_bgm.arp_env  = (g_bgm.arp_env  * td->arp_dec)  >> 8;
        g_bgm.bass_env = (g_bgm.bass_env * td->bass_dec) >> 8;

        if (g_bgm.lead_cut > 60) g_bgm.lead_cut -= 3;
        if (g_bgm.arp_cut  > 52) g_bgm.arp_cut  -= 5;
        if (g_bgm.bass_cut > 48) g_bgm.bass_cut -= (td->bass_mode == BASS_ACID_303) ? 4 : 2;
        g_bgm.sidechain = (g_bgm.sidechain * 214) >> 8;
    }

    /* 1. Polyphonic Studio Sampler Bus (5 voices: Kick, Amen Snare, 909 Hats, Scratches, Chord/Vocal Stabs) */
    for (v = 0; v < BGM_SMP_VOICES; ++v) {
        synth_voice_t *vc = &g_bgm.smp_v[v];
        const synth_pcm_t *sp;
        uint32_t idx0;
        int32_t s0, s1, frac, out_s;

        if (!vc->active) continue;
        sp = &g_smp[vc->id];
        idx0 = vc->pos_fp >> 16;
        if ((int)idx0 >= sp->length || !sp->samples) {
            vc->active = false;
            continue;
        }
        s0 = (int32_t)sp->samples[idx0];
        s1 = ((int)(idx0 + 1u) < sp->length) ? (int32_t)sp->samples[idx0 + 1u] : s0;
        frac = (int32_t)((vc->pos_fp >> 8) & 0xFFu);
        out_s = ((s0 + (((s1 - s0) * frac) >> 8)) * vc->vol_q8) >> 8;
        vc->pos_fp += vc->step_fp;

        if (vc->send_dly) {
            synth_bus += out_s;
            dly_send  += (out_s >> 2);
        } else {
            drum_bus += out_s;
        }
    }

    /* 2. Live Harmonic Synth Lead (FM Acid / Detuned Supersaw) */
    if (g_bgm.lead_env > 12) {
        int32_t raw;
        g_bgm.lead_ph += g_bgm.lead_inc;
        if (td->lead_mode == LEAD_FM_ACID) {
            int32_t mod_idx, car_idx, fm_s, saw_s;
            g_bgm.lead_ph2 += (g_bgm.lead_inc << 1) + (g_bgm.lead_inc >> 2);
            mod_idx = (g_sin_lut[g_bgm.lead_ph2 >> 24] * 3) >> 3;
            car_idx = ((int32_t)(g_bgm.lead_ph >> 24) + mod_idx) & 255;
            fm_s = g_sin_lut[car_idx];
            saw_s = ((int32_t)(g_bgm.lead_ph >> 24) - 128) << 1;
            raw = (((fm_s + saw_s) >> 1) * g_bgm.lead_env) >> 8;
        } else {
            int32_t s1, s2;
            g_bgm.lead_ph2 += g_bgm.lead_inc + (g_bgm.lead_inc >> 7);
            s1 = (int32_t)(g_bgm.lead_ph  >> 24) - 128;
            s2 = (int32_t)(g_bgm.lead_ph2 >> 24) - 128;
            raw = (((s1 + s2) >> 1) * g_bgm.lead_env) >> 7;
        }
        g_bgm.lead_lp += ((raw - g_bgm.lead_lp) * g_bgm.lead_cut) >> 8;
        synth_bus += g_bgm.lead_lp;
        dly_send  += (g_bgm.lead_lp >> 2);
    }

    /* 3. Live Filtered 16th-Note Acid Saw Pluck (smooth filtered motion, zero harsh NES square!) */
    if (g_bgm.arp_env > 12) {
        int32_t saw, raw;
        g_bgm.arp_ph += g_bgm.arp_inc;
        saw = (int32_t)(g_bgm.arp_ph >> 24) - 128;
        raw = (saw * g_bgm.arp_env) >> 7;
        g_bgm.arp_lp += ((raw - g_bgm.arp_lp) * g_bgm.arp_cut) >> 8;
        synth_bus += g_bgm.arp_lp;
        dly_send  += (g_bgm.arp_lp >> 2);
    }

    /* 4. Live Overdriven TB-303 Acid / Reese DnB / Slap-Funk Bass */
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
            int32_t sub = g_sin_lut[g_bgm.bass_ph >> 24];
            int32_t saw = ((int32_t)((g_bgm.bass_ph << 1) >> 24) - 128) << 1;
            raw = (((sub * 2 + saw) >> 1) * g_bgm.bass_env) >> 8;
        }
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

    /* 5. Tempo-Synced 3/16th-Note Dub Delay Line (adds huge studio club space & rhythmic motion!) */
    {
        int32_t dly_len = td->step_samples * 3;
        int32_t rd_idx, dly_out, fb_in;
        if (dly_len > BGM_DELAY_MASK - 8) dly_len = BGM_DELAY_MASK - 8;
        rd_idx = (g_bgm.delay_wr - dly_len) & BGM_DELAY_MASK;
        dly_out = (int32_t)g_delay_buf[rd_idx];
        /* Warm analog darkening LPF on feedback path */
        g_bgm.delay_lp += ((dly_out - g_bgm.delay_lp) * 140) >> 8;
        fb_in = dly_send + ((g_bgm.delay_lp * (int32_t)td->delay_fb) >> 8);
        if (fb_in > 16384) fb_in = 16384;
        if (fb_in < -16384) fb_in = -16384;
        g_delay_buf[g_bgm.delay_wr] = (int16_t)fb_in;
        g_bgm.delay_wr = (g_bgm.delay_wr + 1) & BGM_DELAY_MASK;
        synth_bus += (g_bgm.delay_lp * 180) >> 8;
    }

    /* Sidechain pump: studio kick cleanly ducks synth + dub delay bus */
    sc_gain = 256 - g_bgm.sidechain;
    if (sc_gain < 84) sc_gain = 84;
    synth_bus = (synth_bus * sc_gain) >> 8;

    /* Club master bus makeup gain (~1.75x) so BGM hits full WipEout/SSX loudness */
    return ((synth_bus + drum_bus) * 448) >> 8;
}

/* ============================================================================
 * Init-time Studio Sample Bank & SFX Synthesis (runs once at boot, float DSP OK)
 * ============================================================================ */
static float osc_square(float phase) {
    float p = phase - floorf(phase);
    return (p < 0.5f) ? 1.0f : -1.0f;
}

static float osc_saw(float phase) {
    float p = phase - floorf(phase);
    return 2.0f * p - 1.0f;
}

static float osc_triangle(float phase) {
    float p = phase - floorf(phase);
    return (p < 0.5f) ? (4.0f * p - 1.0f) : (3.0f - 4.0f * p);
}

static float osc_sine(float phase) {
    return sinf(phase * DCG_TAU);
}

static float soft_sat_f(float x, float drive) {
    float y = x * drive;
    return y / (1.0f + fabsf(y) * 0.55f);
}

static uint32_t step_noise(uint32_t *lfsr) {
    uint32_t bit = ((*lfsr >> 0) ^ (*lfsr >> 2) ^ (*lfsr >> 3) ^ (*lfsr >> 5)) & 1u;
    *lfsr = (*lfsr >> 1) | (bit << 15);
    return *lfsr;
}

static float rand_white(uint32_t *lfsr) {
    return ((float)(step_noise(lfsr) & 1023u) / 512.0f) - 1.0f;
}

static void build_pcm(synth_pcm_t *dst, float dur_sec, float peak_amp,
                      void (*gen)(float t, float nt, float *st, uint32_t *lfsr, float *out)) {
    int len = (int)(dur_sec * (float)DCG_AUDIO_SAMPLE_RATE);
    int16_t *buf;
    int i;
    float st[12];
    uint32_t lfsr = 0xACE1u;

    memset(st, 0, sizeof(st));
    if (len < 64) len = 64;
    buf = (int16_t *)calloc((size_t)len, sizeof(int16_t));
    if (!buf) return;

    for (i = 0; i < len; ++i) {
        float t = (float)i / (float)DCG_AUDIO_SAMPLE_RATE;
        float nt = (float)i / (float)len;
        float s = 0.0f;
        gen(t, nt, st, &lfsr, &s);
        if (i < 24) s *= (float)i / 24.0f;
        if (len - i < 96) s *= (float)(len - i) / 96.0f;
        s = dcg_clampf(s, -1.0f, 1.0f);
        buf[i] = (int16_t)(s * peak_amp);
    }
    dst->samples = buf;
    dst->length  = len;
}

/* --- 16 Pre-Synthesized Studio Breakbeat / Turntablism / Rave Samples --- */

static void gen_smp_kick_punch(float t, float nt, float *st, uint32_t *l, float *out) {
    float f_sub = 44.0f + 165.0f * expf(-t * 42.0f);
    float f_mid = 85.0f + 320.0f * expf(-t * 85.0f);
    float click = rand_white(l) * expf(-t * 480.0f) * 0.65f;
    st[0] += f_sub / (float)DCG_AUDIO_SAMPLE_RATE;
    st[1] += f_mid / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = soft_sat_f(osc_sine(st[0]) * 0.85f * expf(-nt * 3.8f) +
                      osc_sine(st[1]) * 0.40f * expf(-nt * 9.5f) + click, 1.45f);
}

static void gen_smp_kick_break(float t, float nt, float *st, uint32_t *l, float *out) {
    float f = 52.0f + 125.0f * expf(-t * 55.0f);
    float grit = rand_white(l) * expf(-t * 140.0f) * 0.35f;
    st[0] += f / (float)DCG_AUDIO_SAMPLE_RATE;
    st[1] += 0.25f * (grit - st[1]); /* Band-limited woody punch */
    *out = soft_sat_f(osc_sine(st[0]) * 0.90f * expf(-nt * 4.5f) + st[1], 1.65f);
}

static void gen_smp_snare_amen(float t, float nt, float *st, uint32_t *l, float *out) {
    /* Layered Amen Break Snare: dual-pitched drum shell + band-passed wire + vinyl crunch */
    float f1 = 192.0f + 130.0f * expf(-t * 65.0f);
    float f2 = 340.0f + 110.0f * expf(-t * 80.0f);
    float n = rand_white(l);
    float hp, wire;
    st[0] += f1 / (float)DCG_AUDIO_SAMPLE_RATE;
    st[1] += f2 / (float)DCG_AUDIO_SAMPLE_RATE;
    hp = n - st[2];
    st[2] = n * 0.65f + st[2] * 0.35f;
    st[3] += 0.45f * (hp - st[3]);
    wire = st[3] * expf(-nt * 5.2f) * 1.15f;
    *out = soft_sat_f((osc_sine(st[0]) * 0.65f + osc_triangle(st[1]) * 0.35f) * expf(-nt * 9.5f) + wire, 1.55f);
}

static void gen_smp_snare_clap(float t, float nt, float *st, uint32_t *l, float *out) {
    /* Warehouse 909 Snare + 3-tap micro-staggered handclap */
    float n = rand_white(l);
    float hp = n - st[1];
    float clap_env = expf(-t * 180.0f) +
                     ((t > 0.009f) ? expf(-(t - 0.009f) * 160.0f) : 0.0f) +
                     ((t > 0.019f) ? expf(-(t - 0.019f) * 24.0f) : 0.0f);
    st[0] += (175.0f + 95.0f * expf(-t * 70.0f)) / (float)DCG_AUDIO_SAMPLE_RATE;
    st[1] = n * 0.5f + st[1] * 0.5f;
    *out = soft_sat_f(osc_sine(st[0]) * 0.45f * expf(-nt * 11.0f) + hp * clap_env * 0.52f, 1.45f);
}

static void gen_smp_ghost_rim(float t, float nt, float *st, uint32_t *l, float *out) {
    float n = rand_white(l);
    float hp = n - st[1];
    st[0] += (260.0f + 180.0f * expf(-t * 120.0f)) / (float)DCG_AUDIO_SAMPLE_RATE;
    st[1] = n * 0.7f + st[1] * 0.3f;
    *out = soft_sat_f((osc_triangle(st[0]) * 0.55f + hp * 0.75f) * expf(-nt * 7.5f), 1.3f);
}

static void gen_smp_hat_909(float t, float nt, float *st, uint32_t *l, float *out, float decay) {
    /* Authentic TR-909 6-oscillator inharmonic metallic square cluster + crisp HPF */
    static const float freqs[6] = { 2150.0f, 2880.0f, 3460.0f, 4490.0f, 5430.0f, 6820.0f };
    float mix = 0.0f, hp;
    int k;
    (void)t;
    for (k = 0; k < 6; ++k) {
        st[k] += freqs[k] / (float)DCG_AUDIO_SAMPLE_RATE;
        mix += osc_square(st[k]);
    }
    mix = mix * 0.14f + rand_white(l) * 0.28f;
    hp = mix - st[6];
    st[6] = mix * 0.55f + st[6] * 0.45f;
    *out = hp * expf(-nt * decay) * 0.95f;
}

static void gen_smp_hat_closed(float t, float nt, float *st, uint32_t *l, float *out) {
    gen_smp_hat_909(t, nt, st, l, out, 6.2f);
}

static void gen_smp_hat_open(float t, float nt, float *st, uint32_t *l, float *out) {
    gen_smp_hat_909(t, nt, st, l, out, 3.6f);
}

static void gen_smp_crash_ride(float t, float nt, float *st, uint32_t *l, float *out) {
    gen_smp_hat_909(t, nt, st, l, out, 2.5f);
}

static void gen_smp_scratch_wikka(float t, float nt, float *st, uint32_t *l, float *out) {
    /* Mix Master Mike "WIKKA-WIKKA!" double vinyl scratch with crossfader chop */
    float cyc = fmodf(nt * 2.0f, 1.0f);
    float vel = (cyc < 0.45f) ? (1.0f + 2.4f * (cyc / 0.45f))
                              : (3.2f - 2.6f * ((cyc - 0.45f) / 0.55f));
    float f = 260.0f * vel;
    float gate = (cyc > 0.42f && cyc < 0.50f) ? 0.12f : 1.0f;
    float raw, bp;
    (void)t;
    st[0] += f / (float)DCG_AUDIO_SAMPLE_RATE;
    st[1] += (f * 2.03f) / (float)DCG_AUDIO_SAMPLE_RATE;
    raw = osc_saw(st[0]) * 0.65f + osc_saw(st[1]) * 0.35f + rand_white(l) * 0.18f;
    /* Sweeping resonant vocal-like formant filter */
    st[2] += 0.34f * (raw - st[3] - st[2] * 0.42f);
    st[3] += 0.34f * st[2];
    bp = st[2];
    *out = soft_sat_f(bp * gate * (1.0f - nt * 0.45f), 1.85f);
}

static void gen_smp_scratch_zing(float t, float nt, float *st, uint32_t *l, float *out) {
    /* High-velocity turntable "CHICKA-ZING!" rewind stab */
    float f = (nt < 0.35f) ? (380.0f + 1650.0f * (nt / 0.35f))
                           : (2030.0f * expf(-(nt - 0.35f) * 3.8f));
    float gate = (nt > 0.32f && nt < 0.38f) ? 0.10f : 1.0f;
    float raw;
    (void)t;
    st[0] += f / (float)DCG_AUDIO_SAMPLE_RATE;
    raw = osc_saw(st[0]) * 0.72f + osc_square(st[0] * 1.5f) * 0.25f + rand_white(l) * 0.22f;
    st[1] += 0.42f * (raw - st[2] - st[1] * 0.38f);
    st[2] += 0.42f * st[1];
    *out = soft_sat_f(st[1] * gate * (1.0f - nt * 0.55f), 1.75f);
}

static void gen_smp_stab_rave(float t, float nt, float *st, uint32_t *l, float *out) {
    /* 90s/2000s Minor-9th Warehouse Rave Chord Stab (C4 = 261.63 Hz: 0, +3, +7, +10, +14 st) */
    static const float ratios[5] = { 1.000f, 1.1892f, 1.4983f, 1.7818f, 2.2449f };
    float mix = 0.0f;
    float cut = 0.08f + 0.58f * expf(-nt * 4.2f);
    int k;
    (void)t; (void)l;
    for (k = 0; k < 5; ++k) {
        st[k] += (261.625f * ratios[k] * (1.0f + ((k & 1) ? 0.004f : -0.004f))) / (float)DCG_AUDIO_SAMPLE_RATE;
        mix += osc_saw(st[k]) * 0.22f;
    }
    st[5] += cut * (mix - st[6] - st[5] * 0.48f);
    st[6] += cut * st[5];
    *out = soft_sat_f(st[6] * expf(-nt * 2.8f), 1.65f);
}

static void gen_smp_stab_hoover(float t, float nt, float *st, uint32_t *l, float *out) {
    /* WipEout 2097 / Alpha Juno Pitch-Swept Hoover Power Stab (root C4) */
    float bend = 1.0f + 0.35f * expf(-nt * 6.5f) - 0.08f * nt;
    float f = 261.625f * bend;
    float mix;
    (void)t; (void)l;
    st[0] += (f * 0.500f) / (float)DCG_AUDIO_SAMPLE_RATE;
    st[1] += (f * 0.992f) / (float)DCG_AUDIO_SAMPLE_RATE;
    st[2] += (f * 1.009f) / (float)DCG_AUDIO_SAMPLE_RATE;
    st[3] += (f * 1.498f) / (float)DCG_AUDIO_SAMPLE_RATE;
    mix = osc_saw(st[0]) * 0.35f + osc_saw(st[1]) * 0.30f +
          osc_saw(st[2]) * 0.30f + osc_square(st[3]) * 0.20f;
    st[4] += (0.14f + 0.44f * expf(-nt * 3.5f)) * (mix - st[4]);
    *out = soft_sat_f(st[4] * expf(-nt * 2.4f), 1.95f);
}

static void gen_smp_stab_brass(float t, float nt, float *st, uint32_t *l, float *out) {
    /* SSX Tricky Funky Synth-Brass / Clav Hit (root C4 + 5th + octave bite) */
    float f = 261.625f * (1.0f + 0.06f * expf(-nt * 18.0f));
    float cut = 0.10f + 0.65f * expf(-nt * 5.0f);
    float mix;
    (void)t; (void)l;
    st[0] += f / (float)DCG_AUDIO_SAMPLE_RATE;
    st[1] += (f * 1.006f) / (float)DCG_AUDIO_SAMPLE_RATE;
    st[2] += (f * 1.498f) / (float)DCG_AUDIO_SAMPLE_RATE;
    st[3] += (f * 2.000f) / (float)DCG_AUDIO_SAMPLE_RATE;
    mix = osc_saw(st[0]) * 0.34f + osc_saw(st[1]) * 0.30f +
          osc_saw(st[2]) * 0.24f + osc_square(st[3]) * 0.16f;
    st[4] += cut * (mix - st[5] - st[4] * 0.55f);
    st[5] += cut * st[4];
    *out = soft_sat_f(st[5] * expf(-nt * 3.1f), 1.65f);
}

static void gen_smp_vocal_chop(float t, float nt, float *st, uint32_t *l, float *out) {
    /* Dual-Formant Electronic Vocal Chop ("HEY / AHH!" — F1~740Hz, F2~1380Hz, root C4) */
    float f = 261.625f * (1.0f + 0.12f * expf(-nt * 9.0f));
    float src;
    (void)t;
    st[0] += f / (float)DCG_AUDIO_SAMPLE_RATE;
    src = osc_saw(st[0]) * 0.85f + rand_white(l) * 0.15f;
    /* Formant 1 bandpass (~740 Hz) */
    st[1] += 0.21f * (src - st[2] - st[1] * 0.28f);
    st[2] += 0.21f * st[1];
    /* Formant 2 bandpass (~1380 Hz) */
    st[3] += 0.39f * (src - st[4] - st[3] * 0.32f);
    st[4] += 0.39f * st[3];
    *out = soft_sat_f((st[1] * 0.72f + st[3] * 0.58f) * expf(-nt * 2.8f), 1.65f);
}

static void gen_smp_perc_break(float t, float nt, float *st, uint32_t *l, float *out) {
    float f = 220.0f + 240.0f * expf(-t * 75.0f);
    st[0] += f / (float)DCG_AUDIO_SAMPLE_RATE;
    st[1] += (f * 1.52f) / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = soft_sat_f((osc_sine(st[0]) * 0.7f + osc_triangle(st[1]) * 0.3f +
                       rand_white(l) * expf(-t * 160.0f) * 0.25f) * expf(-nt * 6.0f), 1.4f);
}

static void gen_smp_riser_sweep(float t, float nt, float *st, uint32_t *l, float *out) {
    /* Adrenaline noise + pitch buildup riser right before Climax drop */
    float f = 240.0f + 1650.0f * nt * nt;
    float cut = 0.05f + 0.55f * nt;
    float raw;
    (void)t;
    st[0] += f / (float)DCG_AUDIO_SAMPLE_RATE;
    raw = osc_saw(st[0]) * 0.45f + rand_white(l) * 0.65f;
    st[1] += cut * (raw - st[2] - st[1] * 0.35f);
    st[2] += cut * st[1];
    *out = soft_sat_f(st[1] * (nt * nt), 1.4f);
}

/* --- 11 Crisp Cyber-Electro Gameplay SFX (10000 peak so music hits front & punchy!) --- */

static void gen_menu_move(float t, float nt, float *st, uint32_t *l, float *out) {
    (void)t; (void)l;
    st[0] += (960.0f + 480.0f * nt) / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_sine(st[0]) * expf(-nt * 7.5f) * 0.50f;
}

static void gen_menu_confirm(float t, float nt, float *st, uint32_t *l, float *out) {
    float freq = (nt < 0.42f) ? 659.25f : 987.77f;
    (void)t; (void)l;
    st[0] += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(st[0]) * 0.7f + osc_triangle(st[0] * 2.0f) * 0.3f) * expf(-nt * 4.5f) * 0.54f;
}

static void gen_countdown_tick(float t, float nt, float *st, uint32_t *l, float *out) {
    (void)t; (void)l;
    st[0] += 660.0f / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(st[0]) * 0.75f + osc_triangle(st[0] * 2.0f) * 0.25f) * expf(-nt * 6.0f) * 0.58f;
}

static void gen_countdown_go(float t, float nt, float *st, uint32_t *l, float *out) {
    float freq = (nt < 0.28f) ? 880.0f : 1318.5f;
    (void)t; (void)l;
    st[0] += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(st[0]) * 0.65f + osc_triangle(st[0]) * 0.35f) * (1.0f - nt * 0.75f) * 0.65f;
}

static void gen_hit_bump(float t, float nt, float *st, uint32_t *l, float *out) {
    float freq = 210.0f * expf(-nt * 2.8f) + 55.0f;
    float n = rand_white(l);
    (void)t;
    st[0] += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(st[0]) * 0.78f + n * 0.22f) * expf(-nt * 7.0f) * 0.70f;
}

static void gen_dash(float t, float nt, float *st, uint32_t *l, float *out) {
    float n = rand_white(l);
    (void)t;
    st[0] += (420.0f + 860.0f * nt) / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(st[0]) * 0.55f + n * 0.30f) * expf(-nt * 4.5f) * 0.54f;
}

static void gen_pickup(float t, float nt, float *st, uint32_t *l, float *out) {
    float freq = (nt < 0.35f) ? 880.0f : ((nt < 0.70f) ? 1174.66f : 1567.98f);
    (void)t; (void)l;
    st[0] += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = osc_sine(st[0]) * (1.0f - nt * 0.65f) * 0.56f;
}

static void gen_fall_out(float t, float nt, float *st, uint32_t *l, float *out) {
    float freq = 520.0f * powf(0.16f, nt);
    float n = rand_white(l);
    (void)t;
    st[0] += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(st[0]) * 0.75f + n * 0.20f * nt) * (1.0f - nt * 0.6f) * 0.66f;
}

static void gen_win_fanfare(float t, float nt, float *st, uint32_t *l, float *out) {
    static const float notes[4] = { 523.25f, 659.25f, 783.99f, 1046.50f };
    int idx = (int)(nt * 4.0f);
    float local;
    (void)t; (void)l;
    if (idx > 3) idx = 3;
    local = nt * 4.0f - (float)idx;
    st[0] += notes[idx] / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(st[0]) * 0.6f + osc_triangle(st[0]) * 0.4f) * (1.0f - local * 0.4f) * 0.60f;
}

static void gen_laser_duel(float t, float nt, float *st, uint32_t *l, float *out) {
    float freq = 1650.0f * expf(-nt * 3.8f) + 220.0f;
    (void)t; (void)l;
    st[0] += freq / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_sine(st[0]) * 0.6f + osc_square(st[0]) * 0.4f) * expf(-nt * 4.0f) * 0.54f;
}

static void gen_buzzer_fail(float t, float nt, float *st, uint32_t *l, float *out) {
    (void)t; (void)l;
    st[0] += 125.0f / (float)DCG_AUDIO_SAMPLE_RATE;
    *out = (osc_triangle(st[0]) * 0.65f + osc_square(st[0] * 1.05f) * 0.35f) * (1.0f - nt * 0.5f) * 0.54f;
}

bool audio_synth_init(void) {
    int i;
    if (g_synth_ready) {
        return true;
    }
    memset(g_sfx, 0, sizeof(g_sfx));
    memset(g_smp, 0, sizeof(g_smp));
    memset(g_voices, 0, sizeof(g_voices));
    memset(g_sfx_cooldown, 0, sizeof(g_sfx_cooldown));

    for (i = 0; i < 256; ++i) {
        float v = sinf(((float)i / 256.0f) * DCG_TAU) * 256.0f;
        int iv = (int)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
        if (iv > 256) iv = 256;
        if (iv < -256) iv = -256;
        g_sin_lut[i] = (int16_t)iv;
    }
    for (i = 0; i < 48; ++i) {
        float ratio = powf(2.0f, (float)(i - 24) / 12.0f);
        g_note_step_q16[i] = (uint32_t)(ratio * 65536.0f + 0.5f);
    }

    /* Pre-render 16 Studio Breakbeat, Turntablism, Vocal & Rave Chord Samples (~210 KB total) */
    build_pcm(&g_smp[SMP_KICK_PUNCH],    0.14f, 9400.0f, gen_smp_kick_punch);
    build_pcm(&g_smp[SMP_KICK_BREAK],    0.12f, 9200.0f, gen_smp_kick_break);
    build_pcm(&g_smp[SMP_SNARE_AMEN],    0.15f, 9200.0f, gen_smp_snare_amen);
    build_pcm(&g_smp[SMP_SNARE_CLAP],    0.16f, 9000.0f, gen_smp_snare_clap);
    build_pcm(&g_smp[SMP_GHOST_RIM],     0.06f, 7600.0f, gen_smp_ghost_rim);
    build_pcm(&g_smp[SMP_HAT_CLOSED],    0.045f, 7200.0f, gen_smp_hat_closed);
    build_pcm(&g_smp[SMP_HAT_OPEN],      0.18f, 7600.0f, gen_smp_hat_open);
    build_pcm(&g_smp[SMP_CRASH_RIDE],    0.38f, 8200.0f, gen_smp_crash_ride);
    build_pcm(&g_smp[SMP_SCRATCH_WIKKA], 0.22f, 8800.0f, gen_smp_scratch_wikka);
    build_pcm(&g_smp[SMP_SCRATCH_ZING],  0.20f, 8600.0f, gen_smp_scratch_zing);
    build_pcm(&g_smp[SMP_STAB_RAVE],     0.24f, 8400.0f, gen_smp_stab_rave);
    build_pcm(&g_smp[SMP_STAB_HOOVER],   0.26f, 8600.0f, gen_smp_stab_hoover);
    build_pcm(&g_smp[SMP_STAB_BRASS],    0.22f, 8400.0f, gen_smp_stab_brass);
    build_pcm(&g_smp[SMP_VOCAL_CHOP],    0.20f, 8400.0f, gen_smp_vocal_chop);
    build_pcm(&g_smp[SMP_PERC_BREAK],    0.09f, 7600.0f, gen_smp_perc_break);
    build_pcm(&g_smp[SMP_RISER_SWEEP],   0.45f, 7800.0f, gen_smp_riser_sweep);

    /* Pre-render 11 Gameplay SFX */
    build_pcm(&g_sfx[SFX_MENU_MOVE],      0.05f, 10000.0f, gen_menu_move);
    build_pcm(&g_sfx[SFX_MENU_CONFIRM],   0.14f, 10000.0f, gen_menu_confirm);
    build_pcm(&g_sfx[SFX_COUNTDOWN_TICK], 0.12f, 10000.0f, gen_countdown_tick);
    build_pcm(&g_sfx[SFX_COUNTDOWN_GO],   0.22f, 10000.0f, gen_countdown_go);
    build_pcm(&g_sfx[SFX_HIT_BUMP],       0.14f, 10000.0f, gen_hit_bump);
    build_pcm(&g_sfx[SFX_DASH],           0.15f, 10000.0f, gen_dash);
    build_pcm(&g_sfx[SFX_PICKUP],         0.16f, 10000.0f, gen_pickup);
    build_pcm(&g_sfx[SFX_FALL_OUT],       0.38f, 10000.0f, gen_fall_out);
    build_pcm(&g_sfx[SFX_WIN_FANFARE],    0.58f, 10000.0f, gen_win_fanfare);
    build_pcm(&g_sfx[SFX_LASER_DUEL],     0.18f, 10000.0f, gen_laser_duel);
    build_pcm(&g_sfx[SFX_BUZZER_FAIL],    0.24f, 10000.0f, gen_buzzer_fail);

    bgm_reset(BGM_TRACK_MENU);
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
    for (i = 0; i < SMP_COUNT; ++i) {
        free(g_smp[i].samples);
        g_smp[i].samples = NULL;
        g_smp[i].length = 0;
    }
    memset(g_voices, 0, sizeof(g_voices));
    memset(g_sfx_cooldown, 0, sizeof(g_sfx_cooldown));
    memset(&g_bgm, 0, sizeof(g_bgm));
    memset(g_delay_buf, 0, sizeof(g_delay_buf));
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

    /* Route 10 high-octane WipEout / SSX studio-sampled tracks via pitch bands on flow SFX */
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
        g_voices[slot].active   = true;
        g_voices[slot].id       = (int)id;
        g_voices[slot].pos_fp   = 0u;
        g_voices[slot].step_fp  = (uint32_t)(clamped_pitch * 65536.0f + 0.5f);
        g_voices[slot].vol_q8   = (int32_t)(clamped_vol * 256.0f + 0.5f);
        g_voices[slot].send_dly = false;
    }
}

/* Pure integer Q16.16/Q8 audio mixer + WipEout/SSX Studio Sampler (0 float, 0 division) */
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
                const synth_pcm_t *sfx;
                uint32_t idx0;
                int32_t s0, s1, frac, interp;

                if (!vc->active) continue;
                sfx = &g_sfx[vc->id];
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

        /* Fast integer master bus punch limiter (linear below 24576, 2:1 knee above, zero wrap) */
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
