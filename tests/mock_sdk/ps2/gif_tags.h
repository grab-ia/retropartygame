#ifndef MOCK_PS2_GIF_TAGS_H
#define MOCK_PS2_GIF_TAGS_H

#include "tamtypes.h"

#define GIF_FLG_PACKED  0
#define GIF_FLG_REGLIST 1
#define GIF_REG_RGBAQ  0x01u
#define GIF_REG_XYZ2   0x05u
#define GIF_REG_AD     0x0eu

#define GIF_SET_TAG(nloop, eop, pre, prim, flg, nreg) \
    (((u64)(nloop)) | (((u64)(eop)) << 15) | (((u64)(pre)) << 46) | \
     (((u64)(prim)) << 47) | (((u64)(flg)) << 58) | (((u64)(nreg)) << 60))

#endif
