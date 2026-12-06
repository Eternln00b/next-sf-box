/*
 * config.c - réglages enregistrés sur la carte SD (CONFIG_DIR/config.cfg :
 *            /nextsfbox, ou /os/NextSFBox avec emuBoot)
 *
 * Fichier texte "clé=valeur" :
 *   filter=1            0 net, 1 sharp-bilinear, 2 lissé
 *   interp=0            puce son : 0 gaussian, 1 cubic, 2 sinc, 3 linear, 4 none
 *   aspect=0            0 4:3, 4 8:7 (pixels carrés), 3 plein écran (VC4_ASPECT_*)
 *   map1_0=0x00040200   joueur 1, bouton SNES 0 (B) : codes physiques (pad.c)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "config.h"
#include "pad.h"
#include "vc4_video.h"

#define CONFIG_FILE	CONFIG_DIR "/config.cfg"

struct config g_config = { VC4_FILTER_SHARP, VC4_ASPECT_GAME };

void config_load(void)
{
	char line[128];
	FILE *f;

	g_config.filter = VC4_FILTER_SHARP;
	g_config.aspect = VC4_ASPECT_GAME;
	g_config.interp = 0;
	pad_map_reset(0);
	pad_map_reset(1);

	f = fopen(CONFIG_FILE, "r");
	if (f == NULL)
		return;

	while (fgets(line, sizeof(line), f)) {
		char *eq = strchr(line, '=');
		int player, n;

		if (eq == NULL)
			continue;
		*eq++ = 0;
		if (strcmp(line, "filter") == 0)
			g_config.filter = atoi(eq);
		else if (strcmp(line, "aspect") == 0)
			g_config.aspect = atoi(eq);
		else if (strcmp(line, "interp") == 0)
			g_config.interp = atoi(eq);
		else if (sscanf(line, "map%d_%d", &player, &n) == 2 && player >= 1
			 && player <= PAD_PLAYERS && n >= 0 && n < PAD_NUM_MAPPABLE) {
			pad_map_load(player - 1, n, (unsigned)strtoul(eq, NULL, 0));
		}
	}
	fclose(f);

	if (g_config.filter < VC4_FILTER_NEAREST || g_config.filter > VC4_FILTER_BILINEAR)
		g_config.filter = VC4_FILTER_SHARP;
	if (g_config.aspect < VC4_ASPECT_GAME || g_config.aspect > VC4_ASPECT_PIXEL)
		g_config.aspect = VC4_ASPECT_GAME;
	if (g_config.interp < 0 || g_config.interp > 4)
		g_config.interp = 0;
	printf("config: %s loaded\n", CONFIG_FILE);
}

int config_save(void)
{
	FILE *f;
	int p, n;

#ifdef EMUBOOT
	mkdir("/os", 0777);		/* déjà là : sans effet */
#endif
	mkdir(CONFIG_DIR, 0777);
	f = fopen(CONFIG_FILE, "w");
	if (f == NULL) {
		printf("config: cannot write %s\n", CONFIG_FILE);
		return -1;
	}
	fprintf(f, "filter=%d\n", g_config.filter);
	fprintf(f, "aspect=%d\n", g_config.aspect);
	fprintf(f, "interp=%d\n", g_config.interp);
	for (p = 0; p < PAD_PLAYERS; p++)
		for (n = 0; n < PAD_NUM_MAPPABLE; n++)
			fprintf(f, "map%d_%d=0x%08X\n", p + 1, n, pad_map_get(p, n));
	fclose(f);
	return 0;
}
