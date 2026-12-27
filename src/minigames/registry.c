#include "minigames/registry.h"

extern const dcg_minigame_t MG_ARENA_BRAWL;
extern const dcg_minigame_t MG_HYPER_SLALOM;
extern const dcg_minigame_t MG_STAR_RUSH;
extern const dcg_minigame_t MG_SPACE_DUEL;
extern const dcg_minigame_t MG_BOMB_TAG;
extern const dcg_minigame_t MG_COLOR_FLOOR;
extern const dcg_minigame_t MG_KING_HILL;
extern const dcg_minigame_t MG_LASER_SWEEP;
extern const dcg_minigame_t MG_ICE_DRIFT;
extern const dcg_minigame_t MG_CYBER_DODGE;
extern const dcg_minigame_t MG_HEX_DROP;
extern const dcg_minigame_t MG_METEOR_BLITZ;
extern const dcg_minigame_t MG_COW_TOSS;
extern const dcg_minigame_t MG_CARROT_PLUNGE;
extern const dcg_minigame_t MG_RHYTHM_BWAAH;
extern const dcg_minigame_t MG_PIG_RODEO;
extern const dcg_minigame_t MG_COIN_FRENZY;
extern const dcg_minigame_t MG_BUMPER_BALLS;

static const dcg_minigame_t *const g_minigames[] = {
    &MG_ARENA_BRAWL,
    &MG_HYPER_SLALOM,
    &MG_STAR_RUSH,
    &MG_SPACE_DUEL,
    &MG_BOMB_TAG,
    &MG_COLOR_FLOOR,
    &MG_KING_HILL,
    &MG_LASER_SWEEP,
    &MG_ICE_DRIFT,
    &MG_CYBER_DODGE,
    &MG_HEX_DROP,
    &MG_METEOR_BLITZ,
    &MG_COW_TOSS,
    &MG_CARROT_PLUNGE,
    &MG_RHYTHM_BWAAH,
    &MG_PIG_RODEO,
    &MG_COIN_FRENZY,
    &MG_BUMPER_BALLS
};

int mg_registry_count(void) {
    return (int)(sizeof(g_minigames) / sizeof(g_minigames[0]));
}

const dcg_minigame_t *mg_registry_get(int index) {
    int cnt = mg_registry_count();
    if (index < 0 || index >= cnt) return NULL;
    return g_minigames[index];
}

const dcg_minigame_t *mg_registry_find(const char *id) {
    int i, cnt = mg_registry_count();
    if (!id) return NULL;
    for (i = 0; i < cnt; ++i) {
        if (g_minigames[i]->id && g_minigames[i]->id[0]) {
            const char *a = g_minigames[i]->id;
            const char *b = id;
            while (*a && *a == *b) { ++a; ++b; }
            if (*a == '\0' && *b == '\0') {
                return g_minigames[i];
            }
        }
    }
    return NULL;
}

#include <math.h>

static mg_bot_diff_t g_bot_diff = MG_BOT_EASY;

mg_bot_diff_t mg_bot_get_difficulty(void) {
    return g_bot_diff;
}

void mg_bot_set_difficulty(mg_bot_diff_t diff) {
    if ((int)diff < 0) diff = MG_BOT_EASY;
    if ((int)diff >= MG_BOT_DIFF_COUNT) diff = MG_BOT_HARD;
    g_bot_diff = diff;
}

const char *mg_bot_difficulty_name(mg_bot_diff_t diff) {
    switch (diff) {
    case MG_BOT_EASY:   return "FACILE";
    case MG_BOT_NORMAL: return "NORMAL";
    case MG_BOT_HARD:   return "DIFFICILE";
    default:            return "FACILE";
    }
}

float mg_bot_speed_scale(void) {
    switch (g_bot_diff) {
    case MG_BOT_EASY:   return 0.60f;
    case MG_BOT_NORMAL: return 0.82f;
    case MG_BOT_HARD:   return 0.98f;
    default:            return 0.60f;
    }
}

float mg_bot_skill(void) {
    switch (g_bot_diff) {
    case MG_BOT_EASY:   return 0.32f;
    case MG_BOT_NORMAL: return 0.66f;
    case MG_BOT_HARD:   return 0.95f;
    default:            return 0.32f;
    }
}

float mg_bot_action_chance(void) {
    switch (g_bot_diff) {
    case MG_BOT_EASY:   return 0.22f;
    case MG_BOT_NORMAL: return 0.58f;
    case MG_BOT_HARD:   return 0.92f;
    default:            return 0.22f;
    }
}

void mg_bot_temper_move(float *ax, float *az, int idx, float t) {
    float x = ax ? *ax : 0.0f;
    float z = az ? *az : 0.0f;
    float len = sqrtf(x * x + z * z);

    if (g_bot_diff == MG_BOT_EASY) {
        float h = sinf(t * 2.3f + (float)idx * 1.9f);
        float mult = (h > 0.55f) ? 0.25f : 0.62f;
        float w = sinf(t * 1.7f + (float)idx * 2.7f) * 0.22f * dcg_minf(len, 1.0f);
        if (len > 0.02f) {
            float px = -z / len;
            float pz =  x / len;
            x = x * mult + px * w;
            z = z * mult + pz * w;
        }
        len = sqrtf(x * x + z * z);
        if (len > 0.68f) {
            float sc = 0.68f / len;
            x *= sc;
            z *= sc;
        }
    } else if (g_bot_diff == MG_BOT_NORMAL) {
        float w = sinf(t * 1.7f + (float)idx * 2.7f) * 0.09f * dcg_minf(len, 1.0f);
        if (len > 0.02f) {
            float px = -z / len;
            float pz =  x / len;
            x = x * 0.82f + px * w;
            z = z * 0.82f + pz * w;
        } else {
            x *= 0.82f;
            z *= 0.82f;
        }
    } else {
        x *= 0.98f;
        z *= 0.98f;
    }

    if (ax) *ax = x;
    if (az) *az = z;
}
