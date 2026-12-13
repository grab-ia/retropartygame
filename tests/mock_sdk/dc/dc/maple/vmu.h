#ifndef MOCK_DC_MAPLE_VMU_H
#define MOCK_DC_MAPLE_VMU_H

#include "dc/maple.h"
#include <stdint.h>

/*
 * Signature alignée sur KallistiOS/KallistiOS commit 60229d9 :
 * kernel/arch/dreamcast/include/dc/maple/vmu.h.
 */
int vmu_draw_lcd(maple_device_t *dev, const void *bitmap);

#endif
