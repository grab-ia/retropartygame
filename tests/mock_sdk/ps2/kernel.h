#ifndef MOCK_PS2_KERNEL_H
#define MOCK_PS2_KERNEL_H
#include "tamtypes.h"

/* Copié de ps2sdk ee/kernel/include/kernel.h (master, lignes 77-81 et 462, déc. 2026). */
#define WRITEBACK_DCACHE  0
#define INVALIDATE_DCACHE 1
#define INVALIDATE_ICACHE 2
#define INVALIDATE_CACHE  3
extern void FlushCache(s32 operation);
#endif
