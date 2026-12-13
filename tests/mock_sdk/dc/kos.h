#ifndef MOCK_KOS_H
#define MOCK_KOS_H

#include <stdint.h>

#define INIT_DEFAULT 0u
#define KOS_INIT_FLAGS(flags) static const uint32_t _mock_kos_init_flags __attribute__((unused)) = (flags)

#endif
