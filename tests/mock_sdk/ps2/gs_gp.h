#ifndef MOCK_PS2_GS_GP_H
#define MOCK_PS2_GS_GP_H

#include "tamtypes.h"

#define GS_REG_PRIM   0x00u
#define GS_REG_RGBAQ  0x01u
#define GS_REG_XYZ2   0x05u
#define GS_REG_TEST_1 0x47u
#define GS_REG_ZBUF_1 0x4eu

#define PRIM_TRIANGLE      0x03
#define PRIM_SPRITE        0x06
#define PRIM_SHADE_FLAT    0x00
#define PRIM_SHADE_GOURAUD 0x01

#define GS_SET_PRIM(prim, iip, tme, fge, abe, aa1, fst, ctxt, fix) \
    (((u64)(prim)) | (((u64)(iip)) << 3) | (((u64)(tme)) << 4) | (((u64)(fge)) << 5) | \
     (((u64)(abe)) << 6) | (((u64)(aa1)) << 7) | (((u64)(fst)) << 8) | (((u64)(ctxt)) << 9) | (((u64)(fix)) << 10))

#define GS_SET_RGBAQ(r, g, b, a, q) \
    (((u64)(r)) | (((u64)(g)) << 8) | (((u64)(b)) << 16) | (((u64)(a)) << 24) | (((u64)(q)) << 32))

#define GS_SET_XYZ(x, y, z) \
    (((u64)((u32)(x) & 0xFFFFu)) | (((u64)((u32)(y) & 0xFFFFu)) << 16) | (((u64)(z)) << 32))

#define GS_SET_TEST(ate, atst, aref, afail, date, datm, zte, ztst) \
    (((u64)(ate)) | (((u64)(atst)) << 1) | (((u64)(aref)) << 4) | (((u64)(afail)) << 12) | \
     (((u64)(date)) << 14) | (((u64)(datm)) << 15) | (((u64)(zte)) << 16) | (((u64)(ztst)) << 17))

#endif
