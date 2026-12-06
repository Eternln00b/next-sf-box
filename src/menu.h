/*
 * menu.h - menu en jeu (Select+Start, ou bouton Guide/PS/Home)
 */
#ifndef MENU_H
#define MENU_H

#ifdef __cplusplus
extern "C" {
#endif

/* police déjà chargée (browser_init) ; 0 = ok */
int menu_init(void);

enum { MENU_RESUME, MENU_QUIT };

/* affiche le menu de l'émulateur : jeu en pause (MENU_RESUME ou MENU_QUIT),
 * ou sans jeu depuis le navigateur (lignes du jeu grisées) */
int menu_run(void);


#ifdef __cplusplus
}
#endif

#endif
