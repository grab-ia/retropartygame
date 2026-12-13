#ifndef MOCK_DC_MAPLE_H
#define MOCK_DC_MAPLE_H

#include <stdint.h>

#define MAPLE_FUNC_CONTROLLER 0x01000000u
#define MAPLE_FUNC_LCD        0x04000000u

typedef struct maple_device_t {
    int port;
    int unit;
} maple_device_t;

maple_device_t *maple_enum_type(int n, uint32_t func);
void           *maple_dev_status(maple_device_t *dev);

#endif
