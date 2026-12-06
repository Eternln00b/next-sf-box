/*
 * pad.h - manettes USB de Circle, vues comme une manette Super Nintendo
 *
 * Les boutons sont repérés par leur position, comme sur la manette SNES :
 *   PAD_B = bas, PAD_A = droite, PAD_Y = gauche, PAD_X = haut
 * (sur une manette Xbox : A, B, X, Y ; sur une manette PlayStation :
 * croix, rond, carré, triangle). Les 8 boutons (A, B, X, Y, L, R, Start,
 * Select) se reconfigurent par joueur ; la croix reste la croix.
 */
#ifndef PAD_H
#define PAD_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
	PAD_UP     = 1 << 0,
	PAD_DOWN   = 1 << 1,
	PAD_LEFT   = 1 << 2,
	PAD_RIGHT  = 1 << 3,
	PAD_A      = 1 << 4,
	PAD_B      = 1 << 5,
	PAD_X      = 1 << 6,
	PAD_Y      = 1 << 7,
	PAD_L      = 1 << 8,
	PAD_R      = 1 << 9,
	PAD_START  = 1 << 10,
	PAD_SELECT = 1 << 11,
	PAD_MENU   = 1 << 12,	/* bouton Guide / PS / Home : ouvre le menu */
};

#define PAD_PLAYERS		2
#define PAD_NUM_MAPPABLE	8	/* B, A, Y, X, L, R, Select, Start */

/* boutons enfoncés de la manette idx (0 = joueur 1) */
unsigned gamepad_read(int idx);

/* manettes 1 et 2 réunies (navigation dans les menus) */
unsigned gamepad_read_any(void);

/* --- configuration des boutons --- */

/* bouton SNES n (0..PAD_NUM_MAPPABLE-1) : masque PAD_* et nom affiché */
unsigned    pad_mappable_bit(int n);
const char *pad_mappable_name(int n);

/* boutons physiques bruts de la manette idx, sans la croix : bits 0..15 =
 * boutons d'une manette connue de Circle, bits 16..31 = boutons bruts d'une
 * manette générique ; 0 si pas de manette */
unsigned pad_raw(int idx);

/* 1 si une manette est branchée à cette place */
int pad_connected(int idx);

/* nom lisible d'un code physique (un seul bit de pad_raw) */
const char *pad_code_name(unsigned code);

/* affecte le bouton physique "code" (un seul bit) au bouton SNES n du joueur ;
 * le code est retiré des autres boutons SNES de ce joueur */
void     pad_map_set(int player, int n, unsigned code);
unsigned pad_map_get(int player, int n);	/* ensemble de codes */
void     pad_map_load(int player, int n, unsigned codes);	/* tel quel (config) */
void     pad_map_reset(int player);		/* disposition par défaut */

#ifdef __cplusplus
}
#endif

#endif
