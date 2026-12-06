/*
 * app_main.c - boucle principale du prototype Snes9x sur Circle
 *
 *   navigateur (browser.c) -> jeu (lr_host.c)
 *   en jeu : Select+Start ou Guide -> menu (menu.c) -> reprendre ou quitter
 *
 * Appelée par kernel.cpp ; renvoie CIRCLE_EXIT_HALT pour éteindre le Pi.
 */
#include <stdio.h>

#include "browser.h"
#include "lr_host.h"
#include "pad.h"
#include "menu.h"
#include "config.h"
#include "circle_os.h"

#define BOTH (PAD_SELECT | PAD_START)

/* boucle d'un jeu, jusqu'à "Quitter le jeu" dans le menu */
static void play(void)
{
	unsigned prev = gamepad_read_any();

	for (;;) {
		unsigned keys;

		circle_poll();
		lr_run_frame();		/* attend la synchro verticale (vc4_video_flip) */

		keys = gamepad_read_any();
		if (((keys & BOTH) == BOTH && (prev & BOTH) != BOTH)
		    || ((keys & PAD_MENU) && !(prev & PAD_MENU))) {
			if (menu_run() == MENU_QUIT)
				break;
			keys = gamepad_read_any();
		}
		prev = keys;
	}
}

int app_main(int argc, char *argv[])
{
	static char path[768];
	const char *message = NULL;

	(void)argc;
	(void)argv;

	config_load();
	if (lr_init() != 0 || browser_init() != 0 || menu_init() != 0) {
		printf("app: init failed (GPU ? " FE_DIR "font.ttf ?)\n");
		return CIRCLE_EXIT_REBOOT;
	}

	for (;;) {
		int r = browser_run(path, sizeof(path), message);

		if (r == BROWSER_HALT)
			break;
		if (r == BROWSER_REBOOT)
			return CIRCLE_EXIT_REBOOT;

		printf("app: launching %s\n", path);
		if (lr_load(path) != 0) {
			message = lr_error();
			printf("app: %s\n", message);
			continue;
		}
		message = NULL;

		play();
		lr_unload();
	}

	return CIRCLE_EXIT_HALT;
}
