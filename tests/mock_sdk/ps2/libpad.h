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

/* Valeurs recopiées de ps2sdk/ee/rpc/pad/include/libpad.h (ps2sdk master) ;
 * NON revérifiées localement (pas de toolchain) : la CI `ps2` fait foi (L1). */
#define PAD_TYPE_DIGITAL    0x4
#define PAD_TYPE_ANALOG     0x5
#define PAD_TYPE_DUALSHOCK  0x7
#define PAD_MODECURID       1
#define PAD_MODECUREXID     2
#define PAD_MODECUROFFS     3
#define PAD_MODETABLE       4
#define PAD_MMODE_DIGITAL   0
#define PAD_MMODE_DUALSHOCK 1
#define PAD_MMODE_UNLOCK    2
#define PAD_MMODE_LOCK      3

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
int padInfoMode(int port, int slot, int infoMode, int index);
int padSetMainMode(int port, int slot, int mode, int lock);
int padRead(int port, int slot, struct padButtonStatus *data);

#endif
