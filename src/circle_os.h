/*
 * circle_os.h - interface entre le code C de la plateforme (lr_host.c, browser.c...)
 *               (plat_circle.c, in_circle.c, sndout_circle.c)
 *               et le noyau Circle en C++ (kernel.cpp).
 */
#ifndef CIRCLE_OS_H
#define CIRCLE_OS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- temps ---- */
unsigned int circle_ticks_us(void);		/* compteur 1 MHz */
unsigned long long circle_ticks_us64(void);
void circle_sleep_us(unsigned int us);
void circle_yield(void);		/* laisse tourner les tâches de fond (VCHIQ) */

/* ---- tâches de fond (USB plug-and-play, détection des manettes) ---- */
void circle_poll(void);

/* ---- affichage (framebuffer simple de Circle, RGB565) ---- */
uint16_t *circle_fb_buffer(void);
int  circle_fb_width(void);
int  circle_fb_height(void);
int  circle_fb_pitch(void);		/* en pixels */
void circle_fb_wait_vsync(void);

/* ---- affichage par le GPU (vc4_video.h) ---- */
int  circle_gpu_active(void);		/* 1 = GPU utilisé, 0 = framebuffer simple */

/* ---- manettes ---- */
#define CIRCLE_MAX_PADS 2

struct circle_pad {
	int connected;
	int known;		/* 1 = disposition standard connue de Circle */
	unsigned buttons;	/* masque de boutons Circle (brut si !known) */
	int up, down, left, right;	/* croix (boutons, hat ou axes) */
};
void circle_pad_get(int index, struct circle_pad *pad);

/* ---- son ---- */
#define CIRCLE_SOUND_RATE 48000
int  circle_sound_start(int channels);	/* 0 = ok */
void circle_sound_stop(void);
int  circle_sound_write(const void *data, int bytes); /* non bloquant */
int  circle_sound_queued(void);	/* échantillons en attente (tampon + carte) */

/* ---- cache (pour le code généré dynamiquement) ---- */
void circle_cache_flush(void *start, void *end);

/* boucle principale (app_main.c) ; renvoie CIRCLE_EXIT_* */
#define CIRCLE_EXIT_REBOOT	0
#define CIRCLE_EXIT_HALT	1

/* nom et version du système (colonne Infos du frontend) */
#define OS_NAME		"Next SF-Box"
#define OS_VERSION	"0.1"
int app_main(int argc, char *argv[]);

/* ---- informations sur le matériel ---- */
struct circle_hw {
	char model[48];		/* ex. "Raspberry Pi 3 Model B" */
	char cpu[32];		/* ex. "ARM Cortex-A53" */
	char soc[16];		/* ex. "BCM2837B0" */
	unsigned ram_mb;	/* mémoire totale de la carte */
	unsigned arm_mem_mb;	/* mémoire laissée à l'ARM (le reste va au GPU) */
	unsigned cpu_mhz, cpu_max_mhz;
	unsigned temp_c;
	unsigned sound_core;	/* cœur qui envoie le son (0 = le même que l'émulation) */
	unsigned gpu_core_mhz;	/* fréquence du GPU (gpu_freq) */
	unsigned gpu_v3d_mhz;	/* fréquence du moteur 3D */
	unsigned sdram_mhz;	/* fréquence de la mémoire (sdram_freq) */
	unsigned gpu_mem_mb;	/* mémoire réservée au GPU (gpu_mem) */
};
void circle_hw_info(struct circle_hw *info);

/* ---- multicœur ---- */
unsigned circle_this_core(void);	/* 0 = cœur principal */
unsigned circle_cores_available(void);	/* 1, ou 4 sur Pi 2/3 */

#ifdef __cplusplus
}
#endif

#endif
