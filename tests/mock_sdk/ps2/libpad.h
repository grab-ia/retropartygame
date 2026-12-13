#ifndef MOCK_PS2_LIBPAD_H
#define MOCK_PS2_LIBPAD_H

#include "tamtypes.h"

#define PAD_LEFT     0x0080u
#define PAD_DOWN     0x0040u
#define PAD_RIGHT    0x0020u
#define PAD_UP       0x0010u
#define PAD_START    0x0008u
#define PAD_SELECT   0x0001u
#define PAD_SQUARE   0x8000u
#define PAD_CROSS    0x4000u
#define PAD_CIRCLE   0x2000u
#define PAD_TRIANGLE 0x1000u
#define PAD_R1       0x0800u
#define PAD_L1       0x0400u

#define PAD_STATE_STABLE   6
#define PAD_STATE_FINDCTP1 2

struct padButtonStatus {
    u8  ok;
    u8  mode;
    u16 btns;
    u8  rjoy_h;
    u8  rjoy_v;
    u8  ljoy_h;
    u8  ljoy_v;
    u8  pad[24];
};

int padInit(int mode);
int padEnd(void);
int padPortOpen(int port, int slot, void *padArea);
int padPortClose(int port, int slot);
int padGetState(int port, int slot);
int padRead(int port, int slot, struct padButtonStatus *data);

#endif
