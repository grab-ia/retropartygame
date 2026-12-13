#ifndef MOCK_PS2_PACKET_H
#define MOCK_PS2_PACKET_H

#include "tamtypes.h"

#define PACKET_NORMAL 0
/* Source : ps2dev/ps2sdk f59ffda, ee/packet/include/packet.h (UCAB = Uncached Accelerated, | 0x30000000) */
#define PACKET_UCAB   1

typedef struct packet_t {
    qword_t *data;
    int      qwc;
} packet_t;

packet_t *packet_init(int qwords, int type);
void      packet_free(packet_t *packet);
void      packet_reset(packet_t *packet);

#endif
