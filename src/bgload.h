/*
 * bgload.h - jaquettes chargées et décodées en arrière-plan
 *
 * Pi 2 / 3 : le cœur 2 lit et décode la jaquette du jeu choisi, le cœur 3
 * précharge celles du jeu précédent et du suivant, pendant que le cœur 0
 * continue d'animer le frontend ; le cœur 0 n'a plus qu'à envoyer les pixels
 * au GPU. Pi 1 : seule la jaquette du jeu choisi, chargée tout de suite.
 */
#ifndef BGLOAD_H
#define BGLOAD_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { BG_CURRENT, BG_PREFETCH, BG_WORKERS };

/* à appeler une fois au démarrage du frontend (cœur 0) */
void bgload_init(void);

/* 1 si cet ouvrier existe (BG_PREFETCH : seulement en multicœur) */
int  bgload_available(int worker);

/* demande le chargement d'une image (chemins candidats séparés par '\n') ;
 * id sert à reconnaître la réponse. Une demande en cours est remplacée. */
void bgload_request(int worker, const char *paths, unsigned id, int max_size);

/* 1 si l'ouvrier travaille ou a une demande en attente */
int  bgload_busy(int worker);

/* résultat : 1 = prêt (pix = NULL si échec), 0 = pas encore.
 * Après usage des pixels, appeler bgload_release(). */
int  bgload_poll(int worker, unsigned *id, const unsigned char **pix, int *w, int *h);
void bgload_release(int worker);

/* attend que les ouvriers aient fini (avant de lancer un jeu, d'écrire un fichier) */
void bgload_idle(void);

/* boucles des cœurs 2 et 3 (appelées par sound_core.cpp) */
void circle_core2_main(void);
void circle_core3_main(void);

/* mémoire pour stb_image : malloc sur le cœur 0, zone réservée ailleurs */
void *img_malloc(size_t size);
void *img_realloc(void *p, size_t size);
void  img_free(void *p);

#ifdef __cplusplus
}
#endif

#endif
