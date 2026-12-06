/*
 * browser.h - écran d'accueil : jaquettes, dossiers, menu de l'émulateur
 */
#ifndef BROWSER_H
#define BROWSER_H

#ifdef __cplusplus
extern "C" {
#endif

/* police, dossier de départ ; 0 = ok */
int browser_init(void);

/* résultat de browser_run() */
enum { BROWSER_LAUNCH, BROWSER_HALT, BROWSER_REBOOT };

/* affiche le navigateur jusqu'au choix d'un jeu (chemin dans path) ou à
 * l'arrêt demandé ; message : affiché en rouge (erreur), ou NULL */
int browser_run(char *path, int path_size, const char *message);

#ifdef __cplusplus
}
#endif

#endif
