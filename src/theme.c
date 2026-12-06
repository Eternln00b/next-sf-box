/*
 * theme.c - habillage commun du navigateur et du menu en jeu
 *
 * L'image de fond (1920x1080) est affichée en remplissant l'écran (ui.c :
 * rognée si l'écran n'est pas en 16:9) ; les éléments placés par-dessus
 * utilisent le même repère, mis à l'échelle de la même façon.
 */
#include <stdio.h>

#include "theme.h"
#include "ui.h"
#include "vc4_video.h"

#include "os_paths.h"	/* FE_DIR : /frontend/, ou /os/NextSFBox/frontend/ avec emuBoot */
#define BG_W		1920.0f
#define BG_H		1080.0f

static ui_tex s_bg, s_badge;
static float s_scale, s_ox, s_oy;	/* repère du fond -> écran */

float theme_x(float x) { return s_ox + x * s_scale; }
float theme_y(float y) { return s_oy + y * s_scale; }
float theme_s(float v) { return v * s_scale; }

int theme_init(void)
{
	float W, H, px;

	if (!vc4_video_ready() || ui_init() != 0) {
		printf("theme: no GPU\n");
		return -1;
	}
	W = ui_width();
	H = ui_height();

	/* même cadrage que ui_image_cover() : l'image couvre tout l'écran */
	s_scale = W / BG_W > H / BG_H ? W / BG_W : H / BG_H;
	s_ox = (W - BG_W * s_scale) / 2;
	s_oy = (H - BG_H * s_scale) / 2;

	/* police pixel : tailles multiples de 8 px pour des lettres nettes */
	px = 8.0f * (int)(s_scale * 3 + 0.5f);		/* 24 px en 1080p */
	if (px < 16)
		px = 16;
	if (ui_font_load(FE_DIR "font.ttf", px * 4 / 3, px) != 0) {
		printf("theme: " FE_DIR "font.ttf not found\n");
		return -1;
	}

	if (ui_load_png(FE_DIR "menu_bg.png", &s_bg, 0) != 0)
		printf("theme: " FE_DIR "menu_bg.png missing (black background)\n");
	if (ui_load_png(FE_DIR "badge.png", &s_badge, 512) == 0)
		printf("theme: badge %dx%d\n", s_badge.w, s_badge.h);
	return 0;
}

void theme_begin(void)
{
	ui_begin(0, 0, 0);
	if (s_bg.id)
		ui_image_cover(&s_bg, 1.0f);

	/* badge : en bas à gauche, 180 px de haut au plus, proportions gardées */
	if (s_badge.id) {
		float h = 170, w = h * s_badge.w / s_badge.h;

		if (w > 190) {
			w = 190;
			h = w * s_badge.h / s_badge.w;
		}
		ui_image(&s_badge, theme_x(130 - w / 2), theme_y(975 - h / 2),
			 theme_s(w), theme_s(h), 1.0f);
	}

	/* cadre sombre derrière le texte : les rayures restent visibles autour */
	ui_rect(theme_x(THEME_AREA_X0 - 30), theme_y(THEME_AREA_Y0 - 20),
		theme_s(THEME_AREA_X1 - THEME_AREA_X0 + 60),
		theme_s(THEME_AREA_Y1 - THEME_AREA_Y0 + 40), 0x000000, 0.6f);
}
