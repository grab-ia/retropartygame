#ifndef MOCK_PS2_DMA_H
#define MOCK_PS2_DMA_H

#include "tamtypes.h"
#define DMA_CHANNEL_GIF 2

int  dma_channel_initialize(int channel, void *handler, int flags);
void dma_channel_fast_waits(int channel);
int  dma_channel_send_normal(int channel, void *data, int qwc, int flags, int spr);
void dma_channel_wait(int channel, int timeout);

#endif
