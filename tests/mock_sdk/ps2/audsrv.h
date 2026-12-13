#ifndef MOCK_PS2_AUDSRV_H
#define MOCK_PS2_AUDSRV_H

#define MAX_VOLUME 100

struct audsrv_fmt_t {
    int bits;
    int freq;
    int channels;
};

int audsrv_init(void);
int audsrv_quit(void);
int audsrv_set_format(struct audsrv_fmt_t *fmt);
int audsrv_set_volume(int volume);
int audsrv_play_audio(const char *chunk, int bytes);

#endif
