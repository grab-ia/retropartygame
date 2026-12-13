#ifndef DCG_PLATFORM_H
#define DCG_PLATFORM_H

#include "core/input.h"

bool     platform_init(const char *title, int width, int height);
void     platform_shutdown(void);
void     platform_poll_input(dcg_input_t *input);
uint64_t platform_get_time_ms(void);
void     platform_set_vmu_status(const char *line1, int score);

#endif /* DCG_PLATFORM_H */
