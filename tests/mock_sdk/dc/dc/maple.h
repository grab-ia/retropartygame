#ifndef MOCK_DC_MAPLE_H
#define MOCK_DC_MAPLE_H

#include <stdint.h>

/*
 * Valeurs et signatures alignées sur KallistiOS :
 * kernel/arch/dreamcast/include/dc/maple.h (KOS 2.x / master).
 */
#define MAPLE_FUNC_CONTROLLER 0x01000000u
#define MAPLE_FUNC_MEMCARD    0x02000000u
#define MAPLE_FUNC_LCD        0x04000000u
#define MAPLE_FUNC_CLOCK      0x08000000u

typedef struct maple_device_t {
    int      valid;
    int      port;
    int      unit;
    uint32_t functions;
} maple_device_t;

maple_device_t *maple_enum_type(int n, uint32_t func);
void           *maple_dev_status(maple_device_t *dev);

#endif
