#ifndef MOCK_PS2_TAMTYPES_H
#define MOCK_PS2_TAMTYPES_H

#include <stdint.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;

typedef union qword_t {
    u64 dw[2];
    u32 sw[4];
    u8  b[16];
} qword_t;

#endif
