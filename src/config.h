/*
 * config.h - réglages enregistrés sur la carte SD (CONFIG_DIR/config.cfg)
 */
#ifndef CONFIG_H
#define CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

#include "os_paths.h"	/* CONFIG_DIR : /nextsfbox, ou /os/NextSFBox avec emuBoot */

struct config {
	int filter;		/* VC4_FILTER_* */
	int aspect;		/* VC4_ASPECT_* */
	int interp;		/* interpolation de la puce son (lr_interp_name) */
};

extern struct config g_config;

/* lit le fichier (réglages + boutons de pad.c) ; valeurs par défaut sinon */
void config_load(void);

/* écrit le fichier ; 0 = ok */
int  config_save(void);

#ifdef __cplusplus
}
#endif

#endif
