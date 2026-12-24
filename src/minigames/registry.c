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
