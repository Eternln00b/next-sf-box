/*
 * browser.c - écran d'accueil façon mini-console de salon
 *
 * Une rangée de jaquettes défile horizontalement (le jeu choisi au centre,
 * plus grand) ; les dossiers et sous-dossiers s'ouvrent comme des jeux. En
 * haut : menu de l'émulateur (menu.c), redémarrer, éteindre ; en bas, le
 * bandeau NEXT SF-BOX, l'aide (boutons de la manette) et le voyant
 * d'alimentation (home_bg.png).
 *
 *   Gauche / Droite    : choisir (maintenu : défile)
 *   L / R              : 5 par 5
 *   A, Start           : ouvrir le dossier / lancer le jeu
 *   B                  : dossier parent
 *   Haut / Bas         : icônes du haut / retour aux jeux
 * Icônes du haut : menu de l'émulateur, redémarrer, éteindre (A pour
 * choisir, A encore pour confirmer).
 *
 * Jaquettes (PNG ou JPG) : d'abord celles d'un gamelist.xml (scrapers
 * EmulationStation, Batocera, Recalbox, Skraper...), qui donne aussi le nom
 * du jeu ; sinon une image du même nom que le jeu dans les dossiers usuels
 * (voir cover_paths). Elles sont lues et décodées sur les cœurs 2 et 3
 * (bgload.c) ; seules celles autour du jeu choisi restent dans le GPU.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>

#include "browser.h"
#include "pad.h"
#include "ui.h"
#include "theme.h"
#include "menu.h"
#include "bgload.h"
#include "vc4_video.h"
#include "circle_os.h"

#define MAX_ENTRIES	2048
#include "os_paths.h"	/* FE_DIR : /frontend/, ou /os/NextSFBox/frontend/ avec emuBoot */
#define COVER_MAX	512		/* taille maximale d'une jaquette décodée */
#define KEEP		4		/* jaquettes gardées de chaque côté du choix */

static const char *const start_dirs[] = { "/roms/snes", "/roms/sfc", "/roms", "/" };
static const char *const exts[] = { ".sfc", ".smc", ".fig", ".swc", ".bs", ".st", ".zip", NULL };

/* couleurs de l'écran d'accueil (fond clair) */
#define C_TEXT		0x2C2C34
#define C_DIM		0x5C5C64
#define C_SELECT	0xC8101E
#define C_ERROR		0xC8101E
#define C_TITLE		0xF4F4F6	/* sur le circuit imprimé (fond sombre) */
#define C_SHADOW	0x061810
#define C_ALERT		0xFF6A6A
#define C_CARD		0x3C3C46
#define C_CARD_EDGE	0x5A5A66

enum { COVER_NONE, COVER_WAIT, COVER_READY, COVER_MISSING };

struct entry {
	char *name;
	char *title;		/* nom du scraper (gamelist.xml), ou NULL */
	char *image;		/* images du scraper, la meilleure d'abord ('\n'), ou NULL */
	char *logo;		/* logos du scraper (wheel, marquee) : en dernier recours */
	int is_dir;
	int cover;		/* COVER_* */
	ui_tex tex;
};

/* nom affiché : celui du scraper, sinon le fichier sans extension */
static const char *display_name(const struct entry *e, char *buf, size_t size)
{
	char *dot;

	if (e->title)
		return e->title;
	snprintf(buf, size, "%s", e->name);
	dot = strrchr(buf, '.');
	if (dot && dot != buf && !e->is_dir)
		*dot = 0;
	return buf;
}

static struct entry s_ent[MAX_ENTRIES];
static int s_count, s_sel;
static char s_dir[512], s_root[512];
static float s_scroll;			/* position affichée (animée vers s_sel) */
static unsigned s_gen;			/* change à chaque dossier : réponses périmées */
static int s_pending[BG_WORKERS] = { -1, -1 };	/* jaquette demandée à chaque ouvrier */
static ui_tex s_bg, s_folder;

/* icônes du haut */
enum { ICON_MENU, ICON_RESTART, ICON_POWER, ICON_COUNT };
static const char *const icon_files[ICON_COUNT] = { "gear.png", "restart.png", "power.png" };
static const char *const icon_names[ICON_COUNT] = { "Snes9x menu", "Restart", "Power off" };
static ui_tex s_icon[ICON_COUNT];

/* boutons de la manette pour l'aide */
enum { GLYPH_DPAD, GLYPH_A, GLYPH_B, GLYPH_L, GLYPH_R, GLYPH_COUNT };
static const char *const glyph_files[GLYPH_COUNT] = {
	"pad_dpad.png", "pad_a.png", "pad_b.png", "pad_l.png", "pad_r.png"
};
static ui_tex s_glyph[GLYPH_COUNT];

/* ---------------------------------------------------------------------- */
/* Jaquettes (chargées en arrière-plan)                                    */
/* ---------------------------------------------------------------------- */

static void cover_free(struct entry *e)
{
	if (e->tex.id)
		ui_free(&e->tex);
	e->cover = COVER_NONE;
}

/* arrête les ouvriers (avant de lire un dossier, de lancer un jeu, le menu) */
static void loader_stop(void)
{
	int i;

	bgload_idle();
	for (i = 0; i < BG_WORKERS; i++) {
		if (s_pending[i] >= 0 && s_pending[i] < s_count
		    && s_ent[s_pending[i]].cover == COVER_WAIT)
			s_ent[s_pending[i]].cover = COVER_NONE;
		s_pending[i] = -1;
	}
}

static void base_name(char *out, size_t size, const char *name)
{
	char *dot;

	snprintf(out, size, "%s", name);
	dot = strrchr(out, '.');
	if (dot && dot != out)
		*dot = 0;
}

/* chemins candidats, séparés par '\n' (bgload_request) : l'image du
 * gamelist.xml, puis les emplacements usuels des scrapers, en PNG puis JPG */
static void cover_paths(const struct entry *e, char *out, size_t size)
{
	static const char *const game_fmt[] = {
		"%s/%s.%s",			/* à côté du jeu */
		"%s/boxart/%s.%s",
		"%s/covers/%s.%s",		/* ES-DE (dossier covers copié) */
		"%s/media/box2dfront/%s.%s",	/* Skraper, Recalbox */
		"%s/media/images/%s.%s",
		"%s/images/%s-thumb.%s",	/* EmulationStation, Batocera */
		"%s/images/%s-image.%s",
		"%s/images/%s.%s",
		NULL
	};
	static const char *const ext[] = { "png", "jpg" };
	char base[300], dir[512], root[512];
	size_t len = 0;
	int f, x;

	out[0] = 0;
#define ADD(...) do { if (len < size) len += snprintf(out + len, size - len, __VA_ARGS__); } while (0)
	if (e->image)
		ADD("%s\n", e->image);

	/* dossiers sans '/' final (sauf la racine, réduite à "") */
	snprintf(dir, sizeof(dir), "%s", strcmp(s_dir, "/") == 0 ? "" : s_dir);
	snprintf(root, sizeof(root), "%s", strcmp(s_root, "/") == 0 ? "" : s_root);

	if (e->is_dir) {
		for (x = 0; x < 2; x++)
			ADD("%s/%s.%s\n%s/%s/folder.%s\n", dir, e->name, ext[x], dir, e->name, ext[x]);
		return;
	}
	base_name(base, sizeof(base), e->name);
	for (f = 0; game_fmt[f]; f++)
		for (x = 0; x < 2; x++) {
			ADD(game_fmt[f], dir, base, ext[x]);
			ADD("\n");
		}
	if (strcmp(root, dir) != 0)
		for (x = 0; x < 2; x++)
			ADD("%s/boxart/%s.%s\n", root, base, ext[x]);
	/* un logo plutôt que rien */
	if (e->logo)
		ADD("%s\n", e->logo);
#undef ADD
}

/* ---------------------------------------------------------------------- */
/* gamelist.xml (scrapers) : nom et image de chaque jeu                    */
/* ---------------------------------------------------------------------- */

/* texte de <tag>...</tag> entre p et end, entités XML décodées ; 0 si absent */
static int xml_tag(const char *p, const char *end, const char *tag, char *out, size_t size)
{
	char open[32], close[32];
	const char *a, *b;
	size_t n = 0;

	snprintf(open, sizeof(open), "<%s>", tag);
	snprintf(close, sizeof(close), "</%s>", tag);
	a = strstr(p, open);
	if (a == NULL || a >= end)
		return 0;
	a += strlen(open);
	b = strstr(a, close);
	if (b == NULL || b > end)
		return 0;
	while (a < b && n + 1 < size) {
		if (*a == '&') {
			static const struct { const char *e; char c; } ent[] = {
				{ "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' },
				{ "&quot;", '"' }, { "&apos;", '\'' },
			};
			int k, done = 0;

			for (k = 0; k < 5 && !done; k++)
				if (strncmp(a, ent[k].e, strlen(ent[k].e)) == 0) {
					out[n++] = ent[k].c;
					a += strlen(ent[k].e);
					done = 1;
				}
			if (!done && a[1] == '#') {
				long c = a[2] == 'x' ? strtol(a + 3, NULL, 16) : strtol(a + 2, NULL, 10);
				const char *semi = strchr(a, ';');

				/* UTF-8 (2 octets au plus : lettres accentuées) */
				if (c < 0x80)
					out[n++] = (char)c;
				else if (c < 0x800 && n + 2 < size) {
					out[n++] = (char)(0xC0 | (c >> 6));
					out[n++] = (char)(0x80 | (c & 0x3F));
				}
				a = semi && semi < b ? semi + 1 : a + 1;
				done = 1;
			}
			if (!done)
				out[n++] = *a++;
		} else
			out[n++] = *a++;
	}
	out[n] = 0;
	/* espaces autour */
	while (n && (out[n - 1] == ' ' || out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == '\t'))
		out[--n] = 0;
	a = out;
	while (*a == ' ' || *a == '\n' || *a == '\r' || *a == '\t')
		a++;
	if (a != out)
		memmove(out, a, strlen(a) + 1);
	return out[0] != 0;
}

/* chemin d'image du gamelist -> chemin sur la carte : "./images/x.png" est
 * relatif au dossier du gamelist ; un chemin absolu d'une autre machine
 * (/userdata/roms/snes/images/x.png) est ramené à son dossier "images/" */
static void resolve_image(const char *list_dir, const char *img, char *out, size_t size)
{
	const char *p = img;

	if (strncmp(p, "./", 2) == 0)
		p += 2;
	if (p[0] != '/') {
		snprintf(out, size, "%s/%s", strcmp(list_dir, "/") == 0 ? "" : list_dir, p);
		return;
	}
	if (strncmp(p, s_root, strlen(s_root)) == 0 && strcmp(s_root, "/") != 0) {
		snprintf(out, size, "%s", p);		/* déjà sur la carte */
		return;
	}
	{
		/* garde les deux derniers éléments : images/x.png */
		const char *last = strrchr(p, '/'), *prev = last;

		while (prev > p && prev[-1] != '/')
			prev--;			/* début de "images/x.png" */
		snprintf(out, size, "%s/%s", strcmp(list_dir, "/") == 0 ? "" : list_dir,
			 prev > p ? prev : last + 1);
	}
}

/* contient s (sans tenir compte des majuscules) */
static int has_ci(const char *str, const char *s)
{
	size_t n = strlen(s);

	for (; *str; str++)
		if (strncasecmp(str, s, n) == 0)
			return 1;
	return 0;
}

/* les scrapers rangent montage, jaquette, capture et logo sous des balises
 * qui varient selon l'outil et ses réglages : on note chaque image d'après sa
 * balise et son chemin. D'abord <image> : chez Skraper, le montage (capture,
 * boîte et logo réunis, media/images/) ; puis la boîte (<box>, <boxart>,
 * <cover>) ; une simple capture passe après la boîte ; les logos (wheel,
 * marquee) à part, en dernier recours */
static int image_score(const char *tag, const char *path)
{
	int score = strcmp(tag, "image") == 0 ? 8
		  : strcmp(tag, "boxart") == 0 || strcmp(tag, "cover") == 0
		    || strcmp(tag, "box") == 0 ? 6
		  : strcmp(tag, "marquee") == 0 || strcmp(tag, "wheel") == 0 ? -2 : 4;

	if (has_ci(path, "box") || has_ci(path, "cover"))
		score += 1;
	if (has_ci(path, "mix"))
		score += 2;
	if (has_ci(path, "screenshot") || has_ci(path, "snap") || has_ci(path, "titlescreen"))
		score -= 3;
	if (has_ci(path, "wheel") || has_ci(path, "marquee") || has_ci(path, "logo"))
		score -= 10;
	return score;
}

static void gamelist_images(struct entry *e, const char *list_dir, const char *p, const char *end)
{
	/* Skraper (profil EmulationStation) : <image> le montage, <box> la
	 * boîte, <thumbnail> le logo (media/wheels) */
	static const char *const tags[] = {
		"box", "boxart", "cover", "thumbnail", "image", "marquee", "wheel"
	};
#define NTAGS	(int)(sizeof(tags) / sizeof(tags[0]))
	char full[NTAGS][700], img[600], good[2800] = "", logos[2800] = "";
	int score[NTAGS], order[NTAGS], n = 0, i, j;

	for (i = 0; i < NTAGS; i++)
		if (xml_tag(p, end, tags[i], img, sizeof(img))) {
			resolve_image(list_dir, img, full[n], sizeof(full[n]));
			score[n] = image_score(tags[i], full[n]);
			order[n] = n;
			n++;
		}
	/* tri par note, la meilleure d'abord */
	for (i = 1; i < n; i++)
		for (j = i; j > 0 && score[order[j]] > score[order[j - 1]]; j--) {
			int t = order[j];

			order[j] = order[j - 1];
			order[j - 1] = t;
		}
	for (i = 0; i < n; i++) {
		char *dst = score[order[i]] > 0 ? good : logos;
		size_t len = strlen(dst);

		snprintf(dst + len, sizeof(good) - len, "%s%s", len ? "\n" : "", full[order[i]]);
	}
	if (good[0])
		e->image = strdup(good);
	if (logos[0])
		e->logo = strdup(logos);
#undef NTAGS
}

/* lit <list_dir>/gamelist.xml et complète les entrées du dossier courant ;
 * rel : chemin du dossier courant vu du gamelist ("" ou "RPG/") */
static void gamelist_apply(const char *list_dir, const char *rel)
{
	char path[600];
	FILE *f;
	long size;
	char *xml, *p;
	int matched = 0;

	snprintf(path, sizeof(path), "%s/gamelist.xml", strcmp(list_dir, "/") == 0 ? "" : list_dir);
	f = fopen(path, "rb");
	if (f == NULL)
		return;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	xml = size > 0 && size < (16L << 20) ? malloc(size + 1) : NULL;
	if (xml == NULL || fread(xml, 1, size, f) != (size_t)size) {
		free(xml);
		fclose(f);
		return;
	}
	fclose(f);
	xml[size] = 0;

	for (p = xml; (p = strstr(p, "<game")) != NULL; ) {
		char *end, gpath[600], name[256];
		const char *rp;
		int i;

		if (p[5] != '>' && p[5] != ' ') {	/* <gameList> */
			p += 5;
			continue;
		}
		end = strstr(p, "</game>");
		if (end == NULL)
			break;
		if (xml_tag(p, end, "path", gpath, sizeof(gpath))) {
			rp = gpath;
			if (strncmp(rp, "./", 2) == 0)
				rp += 2;
			/* même dossier que le gamelist, ou sous-dossier (rel) */
			if (strncmp(rp, rel, strlen(rel)) == 0 && strchr(rp + strlen(rel), '/') == NULL) {
				rp += strlen(rel);
				for (i = 0; i < s_count; i++)
					if (strcmp(s_ent[i].name, rp) == 0)
						break;
				if (i < s_count) {
					if (!s_ent[i].title && xml_tag(p, end, "name", name, sizeof(name)))
						s_ent[i].title = strdup(name);
					if (!s_ent[i].image && !s_ent[i].logo)
						gamelist_images(&s_ent[i], list_dir, p, end);
					matched++;
				}
			}
		}
		p = end;
	}
	/* dossiers : <folder> ... </folder> */
	for (p = xml; (p = strstr(p, "<folder>")) != NULL; ) {
		char *end = strstr(p, "</folder>"), gpath[600], name[256], img[600];
		const char *rp;
		int i;

		if (end == NULL)
			break;
		if (xml_tag(p, end, "path", gpath, sizeof(gpath))) {
			rp = gpath;
			if (strncmp(rp, "./", 2) == 0)
				rp += 2;
			if (strncmp(rp, rel, strlen(rel)) == 0) {
				rp += strlen(rel);
				for (i = 0; i < s_count; i++)
					if (s_ent[i].is_dir && strcmp(s_ent[i].name, rp) == 0) {
						if (!s_ent[i].title && xml_tag(p, end, "name", name, sizeof(name)))
							s_ent[i].title = strdup(name);
						if (!s_ent[i].image && xml_tag(p, end, "image", img, sizeof(img))) {
							char full[700];

							resolve_image(list_dir, img, full, sizeof(full));
							s_ent[i].image = strdup(full);
						}
					}
			}
		}
		p = end;
	}
	free(xml);
	printf("browser: %s: %d games described\n", path, matched);
}

/* une demande par ouvrier libre, la plus proche du jeu choisi d'abord ;
 * réponses reçues -> textures ; jaquettes trop loin -> libérées */
static void covers_update(void)
{
	int wk, i, d;

	for (wk = 0; wk < BG_WORKERS; wk++) {
		const unsigned char *pix;
		unsigned id;
		int w, h;

		if (!bgload_available(wk) || !bgload_poll(wk, &id, &pix, &w, &h))
			continue;
		i = (int)(id & 0xFFF);
		if ((id >> 12) == (s_gen & 0xFFFFF) && i < s_count && i == s_pending[wk]
		    && abs(i - s_sel) <= KEEP + 1) {
			if (pix) {
				ui_upload_rgba(&s_ent[i].tex, pix, w, h);
				s_ent[i].cover = s_ent[i].tex.id ? COVER_READY : COVER_MISSING;
			} else
				s_ent[i].cover = COVER_MISSING;
		} else if (i < s_count && i == s_pending[wk] && s_ent[i].cover == COVER_WAIT)
			s_ent[i].cover = COVER_NONE;
		s_pending[wk] = -1;
		bgload_release(wk);
	}

	for (i = 0; i < s_count; i++)
		if (abs(i - s_sel) > KEEP + 1 && s_ent[i].cover != COVER_WAIT
		    && s_ent[i].cover != COVER_NONE)
			cover_free(&s_ent[i]);

	for (wk = 0; wk < BG_WORKERS; wk++) {
		if (!bgload_available(wk) || s_pending[wk] >= 0 || bgload_busy(wk))
			continue;
		for (d = 0; d <= 2 * KEEP; d++) {
			i = s_sel + ((d & 1) ? (d + 1) / 2 : -(d / 2));
			if (i >= 0 && i < s_count && s_ent[i].cover == COVER_NONE) {
				char paths[4096];

				cover_paths(&s_ent[i], paths, sizeof(paths));
				s_ent[i].cover = COVER_WAIT;
				s_pending[wk] = i;
				bgload_request(wk, paths, ((s_gen & 0xFFFFF) << 12) | (unsigned)i,
					       COVER_MAX);
				break;
			}
		}
	}
}

/* ---------------------------------------------------------------------- */
/* Liste du dossier                                                        */
/* ---------------------------------------------------------------------- */

static int is_dir(const char *path)
{
	DIR *d = opendir(path);

	if (d == NULL)
		return 0;
	closedir(d);
	return 1;
}

static int ext_ok(const char *name)
{
	const char *dot = strrchr(name, '.');
	int i;

	if (dot == NULL)
		return 0;
	for (i = 0; exts[i]; i++)
		if (strcasecmp(dot, exts[i]) == 0)
			return 1;
	return 0;
}

static int cmp_entry(const void *a, const void *b)
{
	const struct entry *x = a, *y = b;

	char a1[300], b1[300];

	if (x->is_dir != y->is_dir)
		return y->is_dir - x->is_dir;		/* dossiers d'abord */
	return strcasecmp(display_name(x, a1, sizeof(a1)), display_name(y, b1, sizeof(b1)));
}

static void join(char *out, size_t size, const char *dir, const char *name)
{
	snprintf(out, size, "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", name);
}

static void scan(const char *dir, const char *select_name)
{
	struct dirent *de;
	DIR *d;
	int i;

	loader_stop();
	for (i = 0; i < s_count; i++) {
		cover_free(&s_ent[i]);
		free(s_ent[i].name);
		free(s_ent[i].title);
		free(s_ent[i].image);
		free(s_ent[i].logo);
	}
	s_count = s_sel = 0;
	s_gen++;
	snprintf(s_dir, sizeof(s_dir), "%s", dir);

	d = opendir(dir);
	if (d == NULL)
		printf("browser: cannot open %s\n", dir);
	while (d != NULL && (de = readdir(d)) != NULL && s_count < MAX_ENTRIES) {
		char full[768];
		int dirp;

		if (de->d_name[0] == '.' || strcasecmp(de->d_name, "boxart") == 0
		    || strcasecmp(de->d_name, "covers") == 0 || strcasecmp(de->d_name, "images") == 0
		    || strcasecmp(de->d_name, "media") == 0 || strcasecmp(de->d_name, "videos") == 0
		    || strcasecmp(de->d_name, "manuals") == 0)
			continue;		/* dossiers d'images des scrapers */
		join(full, sizeof(full), dir, de->d_name);
		dirp = is_dir(full);
		if (!dirp && !ext_ok(de->d_name))
			continue;
		memset(&s_ent[s_count], 0, sizeof(s_ent[0]));
		s_ent[s_count].name = strdup(de->d_name);
		s_ent[s_count].is_dir = dirp;
		if (s_ent[s_count].name)
			s_count++;
	}
	if (d != NULL)
		closedir(d);

	/* gamelist.xml du dossier, puis celui du dossier de départ (chemins
	 * "./RPG/jeu.sfc") */
	gamelist_apply(s_dir, "");
	if (strcmp(s_dir, s_root) != 0 && strncmp(s_dir, s_root, strlen(s_root)) == 0) {
		char rel[512];
		const char *r = s_dir + strlen(s_root);

		while (*r == '/')
			r++;
		snprintf(rel, sizeof(rel), "%s/", r);
		gamelist_apply(s_root, rel);
	}

	qsort(s_ent, s_count, sizeof(s_ent[0]), cmp_entry);

	/* en remontant : le dossier d'où l'on vient reste choisi */
	if (select_name)
		for (i = 0; i < s_count; i++)
			if (strcmp(s_ent[i].name, select_name) == 0)
				s_sel = i;
	s_scroll = (float)s_sel;

	printf("browser: %s: %d entries\n", dir, s_count);
}

/* 0 si l'on est déjà au dossier de départ */
static int go_parent(void)
{
	char parent[512], name[256], *slash;

	if (strcmp(s_dir, s_root) == 0 || strcmp(s_dir, "/") == 0)
		return 0;
	/* copie : scan() réécrit s_dir */
	snprintf(parent, sizeof(parent), "%s", s_dir);
	slash = strrchr(parent, '/');
	snprintf(name, sizeof(name), "%s", slash + 1);
	if (slash == parent)
		slash[1] = 0;		/* "/roms" -> "/" */
	else
		*slash = 0;
	scan(parent, name);
	return 1;
}

/* ---------------------------------------------------------------------- */
/* Dessin (repère 1920x1080 du fond, theme_x/y/s)                          */
/* ---------------------------------------------------------------------- */

#define ROW_Y		570	/* milieu de la rangée */
#define PITCH		490	/* écart entre deux jaquettes */
#define BOX_W		420	/* cadre d'une jaquette (jeu non choisi) */
#define BOX_H		320
#define ZOOM		0.25f	/* agrandissement du jeu choisi */
#define ICON_X		90
#define ICON_Y		22
#define ICON_S		112
#define ICON_STEP	132
#define HINT_Y		960	/* ligne d'aide, dans le bandeau du bas */

enum { FOCUS_ROW, FOCUS_ICONS };

/* ligne d'aide façon mini-console : [bouton] action, centrée entre le logo
 * et le voyant ; glyphs : GLYPH_* (un ou deux, -1 = aucun) */
struct hint {
	int g1, g2;
	const char *text;
};

static void draw_hints(const struct hint *h, int n)
{
	float gh = theme_s(46), gap = theme_s(12), sep = theme_s(50), total = 0, x;
	int i, k;

	for (i = 0; i < n; i++) {
		for (k = 0; k < 2; k++) {
			int g = k ? h[i].g2 : h[i].g1;

			if (g >= 0 && s_glyph[g].id)
				total += gh * s_glyph[g].w / s_glyph[g].h + gap;
		}
		total += ui_text_width(UI_FONT_SMALL, h[i].text) + (i + 1 < n ? sep : 0);
	}
	x = theme_x(1165) - total / 2;		/* milieu entre logo et voyant */
	for (i = 0; i < n; i++) {
		for (k = 0; k < 2; k++) {
			int g = k ? h[i].g2 : h[i].g1;

			if (g >= 0 && s_glyph[g].id) {
				float w = gh * s_glyph[g].w / s_glyph[g].h;

				ui_image(&s_glyph[g], x, theme_y(HINT_Y) - gh / 2, w, gh, 1.0f);
				x += w + gap;
			}
		}
		ui_text(UI_FONT_SMALL, x, theme_y(HINT_Y), h[i].text, C_TEXT, 1.0f);
		x += ui_text_width(UI_FONT_SMALL, h[i].text) + sep;
	}
}

static void frame(float x, float y, float w, float h, float t, unsigned rgb)
{
	ui_rect(x - t, y - t, w + 2 * t, t, rgb, 1.0f);
	ui_rect(x - t, y + h, w + 2 * t, t, rgb, 1.0f);
	ui_rect(x - t, y, t, h, rgb, 1.0f);
	ui_rect(x + w, y, t, h, rgb, 1.0f);
}

/* texte centré sur plusieurs lignes (coupé aux espaces), au plus max_lines */
static void text_wrap(int font, float cx, float cy, float max_w, const char *s,
		      int max_lines, unsigned rgb)
{
	char lines[6][512], word[256];
	int n = 0, i;
	float lh = ui_font_height(font) * 1.35f, y;
	const char *p = s;

	if (max_lines > 6)
		max_lines = 6;
	lines[0][0] = 0;
	while (*p && n < max_lines) {
		size_t len = strcspn(p, " ");
		char test[512];

		snprintf(word, sizeof(word), "%.*s", (int)len, p);
		p += len;
		while (*p == ' ')
			p++;
		snprintf(test, sizeof(test), "%s%s%s", lines[n], lines[n][0] ? " " : "", word);
		if (lines[n][0] == 0 || ui_text_width(font, test) <= max_w)
			snprintf(lines[n], sizeof(lines[n]), "%s", test);
		else if (n + 1 < max_lines) {
			n++;
			snprintf(lines[n], sizeof(lines[n]), "%s", word);
		} else {
			/* plus de place : la dernière ligne prend la suite, coupée */
			snprintf(test, sizeof(test), "%s %s%s%s", lines[n], word,
				 *p ? " " : "", p);
			snprintf(lines[n], sizeof(lines[n]), "%s", test);
			break;
		}
	}
	n++;
	y = cy - (n - 1) * lh / 2;
	for (i = 0; i < n; i++, y += lh) {
		float w = ui_text_width(font, lines[i]);

		if (w > max_w)
			w = max_w;
		ui_text_fit(font, cx - w / 2, y, lines[i], max_w, rgb, 1.0f);
	}
}

/* une jaquette (ou son remplaçant) dans le cadre centré en (cx, cy) */
static void draw_card(const struct entry *e, float cx, float cy, float scale, int selected)
{
	char buf[300];
	const char *name = display_name(e, buf, sizeof(buf));
	float bw = BOX_W * scale, bh = BOX_H * scale, w, h, x, y;

	if (e->is_dir && e->cover != COVER_READY) {
		/* dossier : l'icône, et son nom dessus */
		w = bw;
		h = bw * s_folder.h / (s_folder.w ? s_folder.w : 1);
		if (h > bh || !s_folder.id) {
			h = bh;
			w = s_folder.id ? bh * s_folder.w / s_folder.h : bw;
		}
		x = cx - w / 2;
		y = cy - h / 2;
		if (s_folder.id)		/* (ombre comprise dans l'image) */
			ui_image(&s_folder, theme_x(x), theme_y(y), theme_s(w), theme_s(h), 1.0f);
		else
			ui_rect(theme_x(x), theme_y(y), theme_s(w), theme_s(h), 0xE0A840, 1.0f);
		text_wrap(UI_FONT_SMALL, theme_x(cx), theme_y(cy + h * 0.08f), theme_s(w * 0.82f),
			  name, 3, C_TEXT);
	} else if (e->cover == COVER_READY) {
		/* jaquette : proportions gardées, dans le cadre ; ni ombre ni cadre
		 * rouge (l'image, souvent détourée, se suffit ; le jeu choisi est
		 * déjà plus grand) */
		w = bw;
		h = bw * e->tex.h / e->tex.w;
		if (h > bh) {
			h = bh;
			w = bh * e->tex.w / e->tex.h;
		}
		x = cx - w / 2;
		y = cy - h / 2;
		ui_image(&e->tex, theme_x(x), theme_y(y), theme_s(w), theme_s(h), 1.0f);
		return;
	} else {
		/* pas de jaquette (ou pas encore) : carte sombre avec le nom */
		w = bw;
		h = bh;
		x = cx - w / 2;
		y = cy - h / 2;
		ui_rect(theme_x(x + 8), theme_y(y + 10), theme_s(w), theme_s(h), 0x000000, 0.18f);
		ui_rect(theme_x(x), theme_y(y), theme_s(w), theme_s(h), C_CARD_EDGE, 1.0f);
		ui_rect(theme_x(x + 8), theme_y(y + 8), theme_s(w - 16), theme_s(h - 16), C_CARD, 1.0f);
		ui_rect(theme_x(x + 8), theme_y(y + 8), theme_s(w - 16), theme_s(14), C_SELECT, 1.0f);
		text_wrap(UI_FONT_TINY, theme_x(cx), theme_y(cy + 6), theme_s(w - 56), name, 5,
			  0xF0F0F4);
	}
	if (selected)
		frame(theme_x(x), theme_y(y), theme_s(w), theme_s(h), theme_s(7), C_SELECT);
}

static void draw(const char *message, int focus, int icon, int confirm)
{
	int i;
	char buf[64];

	ui_begin(0.88f, 0.88f, 0.9f);
	if (s_bg.id)
		ui_image_cover(&s_bg, 1.0f);

	/* barre du haut : icônes, dossier courant */
	for (i = 0; i < ICON_COUNT; i++)
		if (s_icon[i].id)
			ui_image(&s_icon[i], theme_x(ICON_X + i * ICON_STEP), theme_y(ICON_Y),
				 theme_s(ICON_S), theme_s(ICON_S), 1.0f);
	if (focus == FOCUS_ICONS) {
		frame(theme_x(ICON_X + icon * ICON_STEP), theme_y(ICON_Y), theme_s(ICON_S),
		      theme_s(ICON_S), theme_s(6), C_SELECT);
		ui_text(UI_FONT_SMALL, theme_x(ICON_X + ICON_COUNT * ICON_STEP + 20),
			theme_y(ICON_Y + ICON_S / 2), icon_names[icon], C_TEXT, 1.0f);
	}
	{
		const char *shown = s_dir;
		float pw;

		if (strncmp(s_dir, s_root, strlen(s_root)) == 0 && strcmp(s_root, "/") != 0) {
			shown = s_dir + strlen(s_root);	/* chemin depuis le départ */
			if (*shown == 0)
				shown = "/";
		}
		pw = ui_text_width(UI_FONT_SMALL, shown);
		if (pw > theme_s(900))
			pw = theme_s(900);
		ui_text_fit(UI_FONT_SMALL, theme_x(1830) - pw, theme_y(62), shown, theme_s(900),
			    C_TEXT, 1.0f);
		snprintf(buf, sizeof(buf), s_count == 1 ? "%d item" : "%d items", s_count);
		ui_text(UI_FONT_TINY, theme_x(1830) - ui_text_width(UI_FONT_TINY, buf),
			theme_y(108), buf, C_DIM, 1.0f);
	}

	/* rangée : du plus loin au plus près, le jeu choisi par-dessus */
	if (s_count == 0)
		ui_text(UI_FONT_SMALL, theme_x(960) - ui_text_width(UI_FONT_SMALL,
			"(no games or folders here)") / 2, theme_y(ROW_Y),
			"(no games or folders here)", C_TITLE, 1.0f);
	{
		int lo = (int)s_scroll - 3, hi = (int)s_scroll + 4, pass;

		for (pass = 0; pass < 2; pass++)
			for (i = lo; i <= hi; i++) {
				float d, cx, scale;

				if (i < 0 || i >= s_count || (pass == 1) != (i == s_sel))
					continue;
				d = i - s_scroll;
				cx = 960 + d * PITCH;
				if (cx < -BOX_W || cx > 1920 + BOX_W)
					continue;
				d = d < 0 ? -d : d;
				scale = 1.0f + ZOOM * (d < 1 ? 1 - d : 0);
				draw_card(&s_ent[i], cx, ROW_Y, scale,
					  i == s_sel && focus == FOCUS_ROW);
			}
	}

	/* nom du jeu choisi au-dessus de la rangée (ou la question) */
	if (confirm >= 0) {
		const char *q = confirm == ICON_POWER ? "Power off the console?" : "Restart the console?";

		text_wrap(UI_FONT_TITLE, theme_x(960) + theme_s(3), theme_y(250) + theme_s(3),
			  theme_s(1700), q, 1, C_SHADOW);
		text_wrap(UI_FONT_TITLE, theme_x(960), theme_y(250), theme_s(1700), q, 1, C_ALERT);
	} else if (message && message[0]) {
		text_wrap(UI_FONT_SMALL, theme_x(960) + theme_s(3), theme_y(250) + theme_s(3),
			  theme_s(1700), message, 2, C_SHADOW);
		text_wrap(UI_FONT_SMALL, theme_x(960), theme_y(250), theme_s(1700), message, 2,
			  C_ALERT);
	}
	else if (s_count > 0) {
		const struct entry *e = &s_ent[s_sel];
		char nbuf[300];
		const char *t = display_name(e, nbuf, sizeof(nbuf));


		/* nom du jeu, clair avec une ombre, sur le circuit imprimé */
		text_wrap(UI_FONT_TITLE, theme_x(960) + theme_s(3), theme_y(250) + theme_s(3),
			  theme_s(1700), t, 1, C_SHADOW);
		text_wrap(UI_FONT_TITLE, theme_x(960), theme_y(250), theme_s(1700), t, 1, C_TITLE);
	}

	/* aide : dans le bandeau du bas, entre logo et voyant */
	if (confirm >= 0) {
		static const struct hint h[] = {
			{ GLYPH_A, -1, "Yes" }, { GLYPH_B, -1, "No" },
		};
		draw_hints(h, 2);
	} else if (focus == FOCUS_ICONS) {
		static const struct hint h[] = {
			{ GLYPH_DPAD, -1, "Choose" }, { GLYPH_A, -1, "OK" }, { GLYPH_B, -1, "Back" },
		};
		draw_hints(h, 3);
	} else {
		static const struct hint h[] = {
			{ GLYPH_DPAD, -1, "Choose" }, { GLYPH_A, -1, "Open" },
			{ GLYPH_B, -1, "Back" }, { GLYPH_L, GLYPH_R, "Jump" },
		};
		draw_hints(h, 4);
	}

	ui_end();
}

/* ---------------------------------------------------------------------- */
/* Interface                                                               */
/* ---------------------------------------------------------------------- */

int browser_init(void)
{
	int i;

	if (theme_init() != 0)
		return -1;
	bgload_init();
	if (ui_load_png(FE_DIR "home_bg.png", &s_bg, 0) != 0)
		printf("browser: " FE_DIR "home_bg.png missing\n");
	ui_load_png(FE_DIR "folder.png", &s_folder, 0);
	for (i = 0; i < ICON_COUNT; i++) {
		char p[64];

		snprintf(p, sizeof(p), FE_DIR "%s", icon_files[i]);
		ui_load_png(p, &s_icon[i], 0);
	}
	for (i = 0; i < GLYPH_COUNT; i++) {
		char p[64];

		snprintf(p, sizeof(p), FE_DIR "%s", glyph_files[i]);
		ui_load_png(p, &s_glyph[i], 0);
	}

	for (i = 0; i < (int)(sizeof(start_dirs) / sizeof(start_dirs[0])); i++)
		if (is_dir(start_dirs[i])) {
			snprintf(s_root, sizeof(s_root), "%s", start_dirs[i]);
			scan(start_dirs[i], NULL);
			break;
		}
	return 0;
}

int browser_run(char *path, int path_size, const char *message)
{
	unsigned prev = gamepad_read_any(), held = 0;
	int repeat = 0, focus = FOCUS_ROW, icon = ICON_MENU, confirm = -1;

	vc4_video_set_vsync(1);
	s_scroll = (float)s_sel;

	for (;;) {
		unsigned keys, pressed;
		int move = 0;

		circle_poll();
		keys = gamepad_read_any();
		pressed = keys & ~prev;
		prev = keys;

		covers_update();

		/* « Power off the console? » / « Restart...? » : A oui, B non */
		if (confirm >= 0) {
			if (pressed & (PAD_A | PAD_START)) {
				loader_stop();
				return confirm == ICON_POWER ? BROWSER_HALT : BROWSER_REBOOT;
			}
			if (pressed & (PAD_B | PAD_DOWN | PAD_LEFT | PAD_RIGHT))
				confirm = -1;
			draw(message, focus, icon, confirm);
			continue;
		}

		/* icônes du haut : Gauche/Droite choisissent, A valide, Bas/B
		 * reviennent aux jeux */
		if (focus == FOCUS_ICONS) {
			if (pressed & PAD_LEFT)  icon = (icon + ICON_COUNT - 1) % ICON_COUNT;
			if (pressed & PAD_RIGHT) icon = (icon + 1) % ICON_COUNT;
			if (pressed & (PAD_DOWN | PAD_B))
				focus = FOCUS_ROW;
			else if (pressed & (PAD_A | PAD_START)) {
				if (icon == ICON_MENU) {
					loader_stop();
					menu_run();		/* menu de l'émulateur, sans jeu */
					prev = gamepad_read_any();
				} else
					confirm = icon;
			}
			draw(message, focus, icon, confirm);
			continue;
		}
		if (pressed & PAD_UP) {
			focus = FOCUS_ICONS;
			draw(message, focus, icon, confirm);
			continue;
		}

		/* répétition quand on maintient gauche / droite */
		if (keys & (PAD_LEFT | PAD_RIGHT)) {
			if (held != (keys & (PAD_LEFT | PAD_RIGHT))) {
				held = keys & (PAD_LEFT | PAD_RIGHT);
				repeat = 0;
			}
			repeat++;
			if (repeat == 1 || (repeat > 20 && repeat % 6 == 0))
				move = (keys & PAD_LEFT) ? -1 : 1;
		} else
			held = 0;

		if (pressed & PAD_L) move = -5;
		if (pressed & PAD_R) move = 5;

		if (move && s_count) {
			s_sel += move;
			if (s_sel < 0)
				s_sel = 0;
			if (s_sel >= s_count)
				s_sel = s_count - 1;
			message = NULL;
		}

		/* A ou Start : ouvrir */
		if ((pressed & (PAD_A | PAD_START)) && s_count) {
			char full[768];

			join(full, sizeof(full), s_dir, s_ent[s_sel].name);
			if (s_ent[s_sel].is_dir) {
				scan(full, NULL);
				message = NULL;
			} else {
				loader_stop();
				snprintf(path, path_size, "%s", full);
				return BROWSER_LAUNCH;
			}
		}
		/* B : dossier parent */
		if (pressed & PAD_B) {
			go_parent();
			message = NULL;
		}

		/* défilement doux vers le jeu choisi */
		s_scroll += (s_sel - s_scroll) * 0.25f;
		if (s_scroll - s_sel < 0.01f && s_sel - s_scroll < 0.01f)
			s_scroll = (float)s_sel;

		draw(message, focus, icon, confirm);
	}
}
