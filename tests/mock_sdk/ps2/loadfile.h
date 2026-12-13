#ifndef MOCK_PS2_LOADFILE_H
#define MOCK_PS2_LOADFILE_H
#include "tamtypes.h"
/* Signatures copiées de ps2sdk ee/kernel/include/loadfile.h (master f59ffda, déc. 2026). */
int SifLoadModule(const char *path, int arg_len, const char *args);
int SifExecModuleBuffer(void *ptr, u32 size, u32 arg_len, const char *args, int *mod_res);
#endif
