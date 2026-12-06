/*
 * ui.h - dessin 2D par le GPU pour le frontend (images PNG, texte, rectangles)
 *
 * Utilise le contexte OpenGL ES 2 ouvert par vc4_video.c. Coordonnées en
 * pixels de l'écran, origine en haut à gauche.
 */
#ifndef UI_H
#define UI_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	unsigned id;		/* texture OpenGL, 0 = pas d'image */
	int w, h;		/* taille en pixels */
} ui_tex;

enum { UI_FONT_TITLE, UI_FONT_SMALL, UI_FONT_TINY, UI_FONT_COUNT };

/* 0 = ok ; le GPU (vc4_video_init) doit être prêt */
int   ui_init(void);
int   ui_width(void);
int   ui_height(void);

/* pixels non carrés (composite) : facteur appliqué aux largeurs dessinées */
void  ui_set_xscale(float xs);
float ui_xscale(void);

/* PNG -> texture ; réduite si plus grande que max_size (0 = pas de limite) */
int   ui_load_png(const char *path, ui_tex *tex, int max_size);
void  ui_free(ui_tex *tex);

/* en deux temps (jaquettes décodées sur un autre cœur, bgload.c) :
 * PNG en mémoire -> pixels RGBA (tout cœur), puis pixels -> texture (cœur 0) */
unsigned char *ui_decode_png(const unsigned char *data, int len, int max_size,
			     int *w, int *h);
void  ui_upload_rgba(ui_tex *tex, const unsigned char *pix, int w, int h);

/* police TrueType, tailles en pixels (caractères Latin-1 : accents français) ;
 * UI_FONT_TINY : 2/3 de small_px (aides en bas d'écran) */
int   ui_font_load(const char *ttf_path, float title_px, float small_px);
float ui_font_height(int font);

/* une image : début (fond effacé), fin (affichage à la synchro verticale) */
void  ui_begin(float r, float g, float b);
void  ui_end(void);

/* dessin ; alpha 0..1 ; couleur 0xRRGGBB */
void  ui_image(const ui_tex *tex, float x, float y, float w, float h, float alpha);
void  ui_image_cover(const ui_tex *tex, float alpha);	/* remplit l'écran, rogne */
void  ui_rect(float x, float y, float w, float h, unsigned rgb, float alpha);

/* texte UTF-8, y = milieu vertical de la ligne ; renvoie la largeur */
float ui_text(int font, float x, float y, const char *utf8, unsigned rgb, float alpha);
float ui_text_width(int font, const char *utf8);
/* idem, coupé avec "..." s'il dépasse max_w */
float ui_text_fit(int font, float x, float y, const char *utf8, float max_w,
		   unsigned rgb, float alpha);

#ifdef __cplusplus
}
#endif

#endif
