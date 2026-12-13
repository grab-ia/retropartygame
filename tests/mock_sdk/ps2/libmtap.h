#ifndef MOCK_PS2_LIBMTAP_H
#define MOCK_PS2_LIBMTAP_H

/* Signatures copiées de ps2sdk ee/rpc/multitap/include/libmtap.h
 * (master f59ffda, déc. 2026). Retour : 1 = succès / multitap connecté. */
extern int mtapInit(void);
extern int mtapPortOpen(int port);
extern int mtapPortClose(int port);
extern int mtapGetConnection(int port);

#endif
