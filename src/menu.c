/*
 * menu.c - menu de l'émulateur : en jeu (Select+Start, ou bouton
 *          Guide/PS/Home), ou sans jeu depuis le navigateur (entrée
 *          "Snes9x menu", comme "Options de PicoDrive" dans AdviceOS)
 *
 *   Reprendre
 *   Sauvegarder l'état   < emplacement >   (<jeu>.st0 ... .st9)
 *   Charger l'état       < emplacement >
 *   Boutons du joueur 1 / 2                (écran de configuration)
 *   Filtre               < net / sharp-bilinear / lissé >
 *   Format               < 4:3 / 16:9 / plein écran >
 *   Redémarrer le jeu
 *   Quitter le jeu
 *
 *   Haut / Bas : choisir   Gauche / Droite : changer   A ou Start : valider
 *   B : remonte d'un cran (écran des boutons -> menu -> jeu), comme dans le
 *   menu de PicoDrive ; Select+Start ne referme pas le menu
 * Les réglages (filtre, format, boutons) sont enregistrés en quittant le
 * menu (config.c).
 */
#include <stdio.h>
#include <string.h>

#include "menu.h"
#include "lr_host.h"
#include "config.h"
#include "pad.h"
#include "ui.h"
#include "theme.h"
#include "vc4_video.h"
#include "circle_os.h"

static int s_slot;		/* emplacement des sauvegardes d'état (0..9) */
static int s_dirty;		/* réglages à enregistrer */

static char s_msg[128];
static unsigned s_msg_rgb;
static int s_msg_frames;

static void message(const char *text, unsigned rgb)
{
	snprintf(s_msg, sizeof(s_msg), "%s", text);
	s_msg_rgb = rgb;
	s_msg_frames = 180;		/* ~3 s */
}

/* ---------------------------------------------------------------------- */
/* Dessin                                                                  */
/* ---------------------------------------------------------------------- */

struct row {
	const char *label;
	char value[64];		/* "" = pas de valeur */
	int dim;		/* grisé (ex. emplacement vide) */
	int adjust;		/* valeur réglable avec Gauche / Droite : < > */
};

/* help : lignes séparées par '\n' (3 au plus), en bas entre badge et titre */
static void draw_rows(const char *title, const char *subtitle,
		      const struct row *rows, int count, int sel, const char *help)
{
	float x = theme_x(THEME_AREA_X0), w = theme_s(THEME_AREA_X1 - THEME_AREA_X0);
	float row_h = theme_s(56), top = theme_y(THEME_AREA_Y0 + (subtitle ? 110 : 80));
	float hx = theme_x(THEME_HELP_X0), hw = theme_s(THEME_HELP_X1 - THEME_HELP_X0);
	int i;

	theme_begin();

	ui_text_fit(UI_FONT_TITLE, x, theme_y(THEME_AREA_Y0 + 20), title, w, THEME_TEXT, 1.0f);
	if (subtitle)
		ui_text_fit(UI_FONT_TINY, x, theme_y(THEME_AREA_Y0 + 64), subtitle, w,
			    THEME_DIM, 1.0f);
	ui_rect(x, theme_y(THEME_AREA_Y0 + (subtitle ? 88 : 52)), w, theme_s(3),
		THEME_SELECT, 1.0f);

	for (i = 0; i < count; i++) {
		float y = top + i * row_h + row_h / 2;
		unsigned rgb = rows[i].dim ? THEME_DIM : THEME_TEXT;

		if (i == sel)
			ui_rect(x - theme_s(16), y - row_h / 2 + theme_s(4), w + theme_s(32),
				row_h - theme_s(8), THEME_SELECT, 1.0f);
		ui_text(UI_FONT_SMALL, x, y, rows[i].label, rgb, 1.0f);
		if (rows[i].value[0]) {
			char v[80];
			float vw;

			snprintf(v, sizeof(v), i == sel && rows[i].adjust ? "< %s >" : "%s",
				 rows[i].value);
			vw = ui_text_width(UI_FONT_SMALL, v);
			ui_text(UI_FONT_SMALL, x + w - vw, y, v,
				rows[i].dim ? THEME_DIM : (i == sel ? THEME_TEXT : THEME_VALUE), 1.0f);
		}
	}

	if (s_msg_frames > 0) {
		s_msg_frames--;
		ui_text_fit(UI_FONT_SMALL, x, theme_y(THEME_AREA_Y1 - 20), s_msg, w,
			    s_msg_rgb, 1.0f);
	}

	if (help) {
		char buf[256], *line, *next;
		int k = 0;

		snprintf(buf, sizeof(buf), "%s", help);
		for (line = buf; line && k < 3; line = next, k++) {
			next = strchr(line, '\n');
			if (next)
				*next++ = 0;
			ui_text_fit(UI_FONT_TINY, hx, theme_y(THEME_HELP_Y + k * 34), line, hw,
				    THEME_DIM, 1.0f);
		}
	}

	ui_end();
}

/* ---------------------------------------------------------------------- */
/* Manette dans les menus                                                  */
/* ---------------------------------------------------------------------- */

struct nav {
	unsigned prev, held;
	int repeat;
};

/* boutons nouvellement enfoncés ; directions répétées si maintenues */
static unsigned nav_read(struct nav *n)
{
	unsigned keys, pressed;

	circle_poll();
	keys = gamepad_read_any();
	pressed = keys & ~n->prev;
	n->prev = keys;

	if (keys & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT)) {
		unsigned dir = keys & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT);

		if (dir != n->held) {
			n->held = dir;
			n->repeat = 0;
		}
		if (++n->repeat > 20 && n->repeat % 5 == 0)
			pressed |= dir;
	} else
		n->held = 0;
	return pressed;
}

/* attend que les boutons du menu soient relâchés (au plus ~1 s) */
static void wait_release(void)
{
	int i;

	for (i = 0; i < 60; i++) {
		circle_poll();
		if (gamepad_read_any() == 0)
			break;
		theme_begin();
		ui_end();
	}
}

/* ---------------------------------------------------------------------- */
/* Boutons d'un joueur, comme le menu "Controls" de PicoDrive :            */
/* on choisit une ligne, on valide, puis on appuie sur le bouton voulu.    */
/* ---------------------------------------------------------------------- */

static void codes_text(unsigned codes, char *out, size_t size)
{
	int bit, n = 0;

	out[0] = 0;
	for (bit = 0; bit < 32; bit++)
		if (codes & (1u << bit)) {
			size_t len = strlen(out);

			if (n == 2) {
				snprintf(out + len, size - len, ", ...");
				break;
			}
			snprintf(out + len, size - len, "%s%s", n ? ", " : "",
				 pad_code_name(1u << bit));
			n++;
		}
	if (n == 0)
		snprintf(out, size, "(none)");
}

#define BIND_FRAMES	300	/* 5 s pour appuyer sur le bouton */

static void map_screen(int player)
{
	enum { N = PAD_NUM_MAPPABLE, DEFAULTS = N, BACK, COUNT };
	struct row rows[COUNT];
	struct nav nav = { 0, 0, 0 };
	char title[64];
	int sel = 0, i, binding = -1, frames = 0;
	unsigned raw_prev, raw, fresh;

	snprintf(title, sizeof(title), "Player %d buttons", player + 1);
	s_msg_frames = 0;
	wait_release();
	nav.prev = gamepad_read_any();
	raw_prev = pad_raw(0) | pad_raw(1);

	for (;;) {
		for (i = 0; i < N; i++) {
			rows[i] = (struct row){ pad_mappable_name(i), "", 0, 0 };
			if (i == binding)
				snprintf(rows[i].value, sizeof(rows[i].value),
					 "press a button... %d", (BIND_FRAMES - frames) / 60 + 1);
			else
				codes_text(pad_map_get(player, i), rows[i].value,
					   sizeof(rows[i].value));
		}
		rows[DEFAULTS] = (struct row){ "Default layout", "", 0, 0 };
		rows[BACK] = (struct row){ "Back", "", 0, 0 };

		draw_rows(title, pad_connected(player) ? "D-pad: fixed" :
			  "Controller not connected (settings apply once it is)",
			  rows, COUNT, sel, binding >= 0 ?
			  "Now press the button to use\n(wait 5 s to keep the current one)" :
			  "Up/Down: select   Any button/Right: change\nLeft: back");

		circle_poll();
		raw = pad_raw(0) | pad_raw(1);
		fresh = raw & ~raw_prev;
		raw_prev = raw;

		/* en attente d'un bouton : lu directement sur la manette du joueur,
		 * sans passer par la configuration actuelle (même fausse) */
		if (binding >= 0) {
			unsigned mine = pad_raw(player) & fresh;

			if (mine) {
				pad_map_set(player, binding, mine & -mine);
				s_dirty = 1;
				binding = -1;
				nav.prev = gamepad_read_any();	/* cet appui ne navigue pas */
			} else if (++frames >= BIND_FRAMES)
				binding = -1;
			continue;
		}

		/* croix : Haut/Bas choisissent, Gauche revient, Droite ouvre la
		 * ligne ; n'importe quel autre bouton ouvre aussi la ligne */
		{
			unsigned pressed = nav_read(&nav);

			if (pressed & PAD_UP)   sel = (sel + COUNT - 1) % COUNT;
			if (pressed & PAD_DOWN) sel = (sel + 1) % COUNT;
			if (pressed & PAD_LEFT)
				break;
			/* (certaines manettes génériques envoient aussi la croix en
			 * boutons : un déplacement n'ouvre pas la ligne) */
			if (pressed & (PAD_UP | PAD_DOWN))
				continue;
			if (!fresh && !(pressed & PAD_RIGHT))
				continue;
		}

		if (sel == BACK)
			break;
		if (sel == DEFAULTS) {
			pad_map_reset(player);
			s_dirty = 1;
			message("Default layout restored", THEME_OK);
			continue;
		}
		/* le bouton qui vient d'ouvrir la ligne ne compte pas : on attend
		 * un nouvel appui (raw_prev le contient déjà) */
		binding = sel;
		frames = 0;
	}
	wait_release();
}

/* ---------------------------------------------------------------------- */
/* Menu de l'émulateur                                                     */
/* ---------------------------------------------------------------------- */

int menu_init(void)
{
	return 0;		/* police, fond : theme_init() (browser_init) */
}

static const char *filter_name(int f)
{
	switch (f) {
	case VC4_FILTER_NEAREST:	return "Sharp (integer)";
	case VC4_FILTER_BILINEAR:	return "Smooth";
	default:			return "Sharp-bilinear";
	}
}

static const char *aspect_name(int a)
{
	switch (a) {
	case VC4_ASPECT_PIXEL:	return "8:7 (square pixels)";
	case VC4_ASPECT_16_9:	return "16:9";
	case VC4_ASPECT_FULL:	return "Full screen";
	default:		return "4:3";
	}
}

/* format suivant / précédent : 4:3 (téléviseur d'époque) -> 8:7 (pixels
 * carrés) -> plein écran. Pas de 16:9 : sur un écran 16:9, c'est le plein
 * écran. */
static int aspect_step(int a, int dir)
{
	static const int order[] = { VC4_ASPECT_GAME, VC4_ASPECT_PIXEL, VC4_ASPECT_FULL };
	int i, n = 3;

	for (i = 0; i < n; i++)
		if (order[i] == a)
			break;
	if (i == n)
		i = 0;
	return order[(i + dir + n) % n];
}

/* ---------------------------------------------------------------------- */
/* Sous-menus : liste de réglages + "Back"                                 */
/* ---------------------------------------------------------------------- */

typedef void (*fill_fn)(struct row *rows);
typedef void (*change_fn)(int row, int dir);

static void list_screen(const char *title, const char *subtitle, int n,
			fill_fn fill, change_fn change)
{
	struct row rows[16];
	struct nav nav = { 0, 0, 0 };
	int sel = 0, back = n, count = n + 1;

	s_msg_frames = 0;
	wait_release();
	nav.prev = gamepad_read_any();

	for (;;) {
		unsigned pressed;

		fill(rows);
		rows[back] = (struct row){ "Back", "", 0, 0 };
		draw_rows(title, subtitle, rows, count, sel,
			  "Up/Down: select   Left/Right: change\nB: back");

		pressed = nav_read(&nav);
		if (pressed & PAD_UP)   sel = (sel + count - 1) % count;
		if (pressed & PAD_DOWN) sel = (sel + 1) % count;
		if (pressed & PAD_B)
			break;
		if (sel == back) {
			if (pressed & (PAD_A | PAD_START | PAD_RIGHT | PAD_LEFT))
				break;
			continue;
		}
		if (pressed & PAD_LEFT)
			change(sel, -1);
		else if (pressed & (PAD_RIGHT | PAD_A | PAD_START))
			change(sel, 1);
	}
	wait_release();
}

/* Display & sound : réglages communs à tous les jeux (config.cfg) */
enum { DS_FILTER, DS_ASPECT, DS_INTERP, DS_COUNT };

static void display_fill(struct row *rows)
{
	rows[DS_FILTER] = (struct row){ "Filter", "", 0, 1 };
	snprintf(rows[DS_FILTER].value, sizeof(rows[0].value), "%s", filter_name(g_config.filter));
	rows[DS_ASPECT] = (struct row){ "Aspect ratio", "", 0, 1 };
	snprintf(rows[DS_ASPECT].value, sizeof(rows[0].value), "%s", aspect_name(g_config.aspect));
	rows[DS_INTERP] = (struct row){ "Audio interpolation", "", 0, 1 };
	snprintf(rows[DS_INTERP].value, sizeof(rows[0].value), "%s", lr_interp_name(g_config.interp));
}

static void display_change(int row, int dir)
{
	switch (row) {
	case DS_FILTER:
		g_config.filter = (g_config.filter + dir + 3) % 3;
		break;
	case DS_ASPECT:
		g_config.aspect = aspect_step(g_config.aspect, dir);
		break;
	case DS_INTERP:
		g_config.interp = (g_config.interp + dir + LR_INTERP_COUNT) % LR_INTERP_COUNT;
		lr_options_changed();		/* appliqué à l'image suivante */
		break;
	}
	s_dirty = 1;
}

/* Game settings : options du cœur propres au jeu (<jeu>.cfg) */
static void game_fill(struct row *rows)
{
	int i;

	for (i = 0; i < LR_OPT_COUNT; i++) {
		rows[i] = (struct row){ lr_opt_label(i), "", 0, 1 };
		snprintf(rows[i].value, sizeof(rows[i].value), "%s", lr_opt_name(i));
	}
}

static void game_change(int row, int dir)
{
	lr_opt_step(row, dir);
}

/* 1 si le jeu a été relancé (région modifiée) */
static int game_screen(void)
{
	int region = lr_opt_get(LR_OPT_REGION);

	list_screen("Game settings",
		    "Saved for this game only  -  Region: the game restarts",
		    LR_OPT_COUNT, game_fill, game_change);
	if (lr_save_options() != 0)
		message("Cannot save game settings (SD card?)", THEME_ERROR);
	if (lr_opt_get(LR_OPT_REGION) != region) {
		if (lr_restart() != 0)
			message(lr_error(), THEME_ERROR);
		return 1;
	}
	return 0;
}

int menu_run(void)
{
	enum { RESUME, SAVE, LOAD, PAD1, PAD2, DISPLAY, GAME, RESET, QUIT, COUNT };
	static const int needs_game[COUNT] = { 0, 1, 1, 0, 0, 0, 1, 1, 1 };
	struct row rows[COUNT];
	struct nav nav = { 0, 0, 0 };
	int ingame = lr_is_loaded();
	int sel = ingame ? RESUME : PAD1, result = MENU_RESUME;
	char title[300], sub[128];

	s_dirty = 0;
	s_msg_frames = 0;
	if (ingame) {
		int iw, ih, ox, oy, ow, oh;

		/* taille du jeu et place de l'image à l'écran (diagnostic) */
		vc4_video_geometry(&iw, &ih, &ox, &oy, &ow, &oh);
		snprintf(title, sizeof(title), "%s", lr_game_name());
		snprintf(sub, sizeof(sub), "Snes9x 1.63  -  game %dx%d, shown %dx%d at %d,%d on %dx%d",
			 iw, ih, ow, oh, ox, oy, vc4_video_width(), vc4_video_height());
	} else {
		snprintf(title, sizeof(title), "Snes9x 1.63");
		snprintf(sub, sizeof(sub), "Emulator menu  -  no game running (B: back)");
	}
	wait_release();
	nav.prev = gamepad_read_any();

	for (;;) {
		unsigned pressed;
		int dir = 0, i, exists = ingame && lr_state_exists(s_slot);

		rows[RESUME] = (struct row){ ingame ? "Resume" : "Back", "", 0, 0 };
		rows[SAVE] = (struct row){ "Save state", "", 0, 1 };
		snprintf(rows[SAVE].value, sizeof(rows[SAVE].value), "Slot %d%s",
			 s_slot + 1, exists ? " (used)" : "");
		rows[LOAD] = (struct row){ "Load state", "", !exists, 1 };
		snprintf(rows[LOAD].value, sizeof(rows[LOAD].value), "Slot %d%s",
			 s_slot + 1, exists || !ingame ? "" : " (empty)");
		rows[PAD1] = (struct row){ "Player 1 buttons", ">", 0, 0 };
		rows[PAD2] = (struct row){ "Player 2 buttons", ">", 0, 0 };
		rows[DISPLAY] = (struct row){ "Display & sound", ">", 0, 0 };
		rows[GAME] = (struct row){ "Game settings", ">", 0, 0 };
		rows[RESET] = (struct row){ "Reset game", "", 0, 0 };
		rows[QUIT] = (struct row){ "Quit game", "", 0, 0 };

		/* sans jeu : les lignes du jeu restent visibles, grisées */
		if (!ingame)
			for (i = 0; i < COUNT; i++)
				if (needs_game[i]) {
					rows[i].dim = 1;
					rows[i].adjust = 0;
					if (rows[i].value[0] == '>')
						rows[i].value[0] = 0;
				}

		draw_rows(title, sub, rows, COUNT, sel,
			  ingame ? "Up/Down: select   Left/Right: change\nA/Start: confirm   B: resume game"
				 : "Up/Down: select   Left/Right: change\nA/Start: confirm   B: back");

		pressed = nav_read(&nav);
		if (pressed & (PAD_UP | PAD_DOWN)) {
			int step = (pressed & PAD_UP) ? COUNT - 1 : 1;

			do
				sel = (sel + step) % COUNT;
			while (!ingame && needs_game[sel]);
		}

		/* Gauche/Droite : change la valeur ; sur une ligne sans valeur, la
		 * croix suffit (Droite valide, Gauche revient) */
		if (rows[sel].adjust) {
			if (pressed & PAD_LEFT)  dir = -1;
			if (pressed & PAD_RIGHT) dir = 1;
		} else {
			if (pressed & PAD_RIGHT)
				pressed |= PAD_A;
			if (pressed & PAD_LEFT)
				pressed |= PAD_B;
		}

		/* B : retour au jeu (ou au navigateur), comme "Back" dans PicoDrive */
		if (pressed & PAD_B)
			break;

		if (dir && (sel == SAVE || sel == LOAD) && ingame)
			s_slot = (s_slot + dir + 10) % 10;

		if (!(pressed & (PAD_A | PAD_START)) || (pressed & PAD_SELECT))
			continue;

		switch (sel) {
		case RESUME:
			goto done;
		case SAVE: {
			char m[64];

			if (lr_save_state(s_slot) == 0) {
				snprintf(m, sizeof(m), "State saved (slot %d)", s_slot + 1);
				message(m, THEME_OK);
			} else
				message("Cannot save state (SD card?)", THEME_ERROR);
			break;
		}
		case LOAD:
			if (!exists)
				message("This slot is empty", THEME_ERROR);
			else if (lr_load_state(s_slot) == 0)
				goto done;		/* reprise directe */
			else
				message("Cannot load state (damaged file?)", THEME_ERROR);
			break;
		case PAD1:
		case PAD2:
			map_screen(sel == PAD1 ? 0 : 1);
			nav.prev = gamepad_read_any();
			break;
		case DISPLAY:
			list_screen("Display & sound", "Same for every game", DS_COUNT,
				    display_fill, display_change);
			nav.prev = gamepad_read_any();
			break;
		case GAME:
			if (game_screen())
				goto done;		/* jeu relancé */
			nav.prev = gamepad_read_any();
			break;
		case RESET:
			lr_reset();
			goto done;
		case QUIT:
			result = MENU_QUIT;
			goto done;
		}
	}

done:
	if (s_dirty)
		config_save();
	wait_release();
	return result;
}
