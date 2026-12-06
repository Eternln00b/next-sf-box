/*
 * theme.h - habillage commun du navigateur et du menu en jeu
 *
 * Fond FE_DIR menu_bg.png (rayures, bandeau "NEXT SF-BOX"), police pixel
 * FE_DIR font.ttf, badge facultatif badge.png en bas à gauche.
 * Repère : coordonnées de l'image de fond (1920x1080), mises à l'échelle.
 */
#ifndef THEME_H
#define THEME_H

#ifdef __cplusplus
extern "C" {
#endif

/* couleurs */
#define THEME_TEXT	0xFFFFFF
#define THEME_DIM	0x808088
#define THEME_VALUE	0xF0C040
#define THEME_SELECT	0xC8101E	/* rouge du bandeau */
#define THEME_OK	0x80FF80
#define THEME_ERROR	0xFF6060

/* GPU, police, fond, badge ; 0 = ok (le fond et le badge sont facultatifs) */
int   theme_init(void);

/* début d'une image : fond, badge, cadre sombre de la zone de texte */
void  theme_begin(void);

/* repère de l'image de fond -> pixels de l'écran */
float theme_x(float x);
float theme_y(float y);
float theme_s(float v);		/* longueur */

/* zone de texte (dans les rayures) et zone d'aide (en bas, entre le badge
 * et le titre), en coordonnées de l'image de fond */
#define THEME_AREA_X0	90
#define THEME_AREA_X1	1510
#define THEME_AREA_Y0	90
#define THEME_AREA_Y1	830
#define THEME_HELP_X0	250
#define THEME_HELP_X1	1110
#define THEME_HELP_Y	920

#ifdef __cplusplus
}
#endif

#endif
