#ifndef MOCK_DC_MAPLE_CONTROLLER_H
#define MOCK_DC_MAPLE_CONTROLLER_H

#include <stdint.h>

/*
 * Valeurs et signatures alignées sur KallistiOS/KallistiOS commit 60229d9 :
 * kernel/arch/dreamcast/include/dc/maple/controller.h.
 */
#define CONT_C          (1u << 0)
#define CONT_B          (1u << 1)
#define CONT_A          (1u << 2)
#define CONT_START      (1u << 3)
#define CONT_DPAD_UP    (1u << 4)
#define CONT_DPAD_DOWN  (1u << 5)
#define CONT_DPAD_LEFT  (1u << 6)
#define CONT_DPAD_RIGHT (1u << 7)
#define CONT_Z          (1u << 8)
#define CONT_Y          (1u << 9)
#define CONT_X          (1u << 10)
#define CONT_D          (1u << 11)
#define CONT_DPAD2_UP    (1u << 12)
#define CONT_DPAD2_DOWN  (1u << 13)
#define CONT_DPAD2_LEFT  (1u << 14)
#define CONT_DPAD2_RIGHT (1u << 15)

typedef struct cont_state_t {
    uint32_t buttons;
    int      ltrig;
    int      rtrig;
    int      joyx;
    int      joyy;
    int      joy2x;
    int      joy2y;
} cont_state_t;

#endif
