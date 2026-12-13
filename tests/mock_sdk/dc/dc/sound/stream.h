#ifndef MOCK_DC_SOUND_STREAM_H
#define MOCK_DC_SOUND_STREAM_H

#include <stdint.h>

/*
 * Constantes et signatures alignées sur KallistiOS/KallistiOS commit 60229d9 :
 * kernel/arch/dreamcast/include/dc/sound/stream.h.
 */
typedef int snd_stream_hnd_t;
#define SND_STREAM_INVALID (-1)

typedef void *(*snd_stream_callback_t)(snd_stream_hnd_t hnd, int smp_req, int *smp_recv);

int              snd_stream_init(void);
void             snd_stream_shutdown(void);
snd_stream_hnd_t snd_stream_alloc(snd_stream_callback_t cb, int bufsize);
void             snd_stream_destroy(snd_stream_hnd_t hnd);
void             snd_stream_start(snd_stream_hnd_t hnd, uint32_t freq, int st);
void             snd_stream_stop(snd_stream_hnd_t hnd);
int              snd_stream_poll(snd_stream_hnd_t hnd);

#endif
