#ifndef MOCK_ARCH_TIMER_H
#define MOCK_ARCH_TIMER_H

#include <stdint.h>

/*
 * Signature alignée sur KallistiOS/KallistiOS commit 60229d9 :
 * kernel/arch/dreamcast/include/arch/timer.h.
 */
uint64_t timer_ms_gettime64(void);

#endif
