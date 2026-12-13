#ifndef DCG_MINIGAME_REGISTRY_H
#define DCG_MINIGAME_REGISTRY_H

#include "core/minigame.h"

int                   mg_registry_count(void);
const dcg_minigame_t *mg_registry_get(int index);
const dcg_minigame_t *mg_registry_find(const char *id);

#endif /* DCG_MINIGAME_REGISTRY_H */
