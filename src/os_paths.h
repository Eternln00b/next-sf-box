/*
 * os_paths.h - dossiers de Next SF-Box sur la carte SD
 *
 * Seul sur la carte (setup.sh, choix 1) : organisation classique, à la
 * racine. Carte emuBoot partagée avec d'autres OS (setup.sh -e, compilé avec
 * EMUBOOT) : tout dans /os/NextSFBox/, à côté du noyau.
 */
#ifndef OS_PATHS_H
#define OS_PATHS_H

#ifdef EMUBOOT
#define OS_DIR		"/os/NextSFBox"
#define FE_DIR		OS_DIR "/frontend/"	/* habillage */
#define CONFIG_DIR	OS_DIR			/* config.cfg */
#else
#define FE_DIR		"/frontend/"
#define CONFIG_DIR	"/nextsfbox"
#endif

#endif
