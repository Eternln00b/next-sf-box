/*
 * lr_host.h - hôte libretro minimal sur Circle
 *
 * Branche un cœur libretro (ici Snes9x) sur la plateforme Circle :
 * image -> GPU (vc4_video), son -> carte son (cœur 1), manettes -> pad.c,
 * fichiers -> carte SD (stdio de circle-stdlib).
 */
#ifndef LR_HOST_H
#define LR_HOST_H

#ifdef __cplusplus
extern "C" {
#endif

/* une fois au démarrage ; 0 = ok */
int  lr_init(void);

/* charge un jeu (chemin complet) ; 0 = ok, sinon message dans lr_error() */
int  lr_load(const char *path);

/* une image d'émulation (image, son, manettes) */
void lr_run_frame(void);

/* enregistre la sauvegarde (SRAM) et décharge le jeu */
void lr_unload(void);

/* dernier message d'erreur */
const char *lr_error(void);

/* 1 si un jeu est chargé */
int  lr_is_loaded(void);

/* nom du jeu (fichier sans extension) */
const char *lr_game_name(void);

/* redémarre le jeu (bouton Reset de la console) */
void lr_reset(void);

/* options du cœur propres à chaque jeu (<jeu>.cfg à côté du jeu) */
enum { LR_OPT_OVERCLOCK, LR_OPT_SUPERFX, LR_OPT_FLICKER, LR_OPT_BLEND,
       LR_OPT_REGION, LR_OPT_CROP_TOP, LR_OPT_CROP_BOTTOM, LR_OPT_CROP_H,
       LR_OPT_COUNT };
const char *lr_opt_label(int opt);	/* "CPU overclock"... */
const char *lr_opt_name(int opt);	/* valeur actuelle, affichée */
int  lr_opt_get(int opt);		/* indice de la valeur actuelle */
void lr_opt_step(int opt, int dir);	/* valeur suivante (+1) / précédente (-1) */
int  lr_opt_needs_restart(int opt);	/* ne s'applique qu'en relançant le jeu */
int  lr_save_options(void);		/* écrit <jeu>.cfg si modifié ; 0 = ok */
int  lr_restart(void);			/* relance le jeu ; 0 = ok */

/* interpolation de la puce son (g_config.interp, commun à tous les jeux) */
#define LR_INTERP_COUNT	5
const char *lr_interp_name(int v);
void lr_options_changed(void);		/* g_config.interp modifié */

/* sauvegardes d'état, emplacements 0..9 : <jeu>.st0 ... ; 0 = ok */
int  lr_save_state(int slot);
int  lr_load_state(int slot);
int  lr_state_exists(int slot);

#ifdef __cplusplus
}
#endif

#endif
