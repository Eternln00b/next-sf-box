/*
 * lr_host.c - hôte libretro minimal sur Circle
 *
 * Ce que fait un "frontend" libretro comme RetroArch, réduit au nécessaire :
 *  - répondre aux questions du cœur (environment) : format de pixels,
 *    dossiers système et sauvegardes ; le reste est refusé (valeurs par
 *    défaut du cœur) ;
 *  - image : envoyée au GPU par vc4_video_flip() (RGB565) ;
 *  - son : le cœur produit ~32 040 Hz stéréo ; converti ici en 48 000 Hz
 *    (interpolation linéaire), avec un léger ajustement du rapport selon le
 *    remplissage de la file de la carte son, pour qu'elle ne se vide ni ne
 *    déborde (l'écran, à ~60 Hz, donne le rythme de l'émulation) ;
 *  - manettes : pad.c, positions SNES ;
 *  - SRAM (sauvegardes des cartouches) : <rom>.srm à côté du jeu, lue au
 *    chargement, écrite au déchargement ;
 *  - sauvegardes d'état : <rom>.st0 à <rom>.st9 (retro_serialize) ;
 *  - jeux dans un .zip : premier fichier SNES de l'archive (zipfile.c).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "libretro.h"
#include "lr_host.h"
#include "pad.h"
#include "vc4_video.h"
#include "config.h"
#include "zipfile.h"
#include "circle_os.h"

#define SYSTEM_DIR	"/snes9x/system"	/* BIOS éventuels (BS-X, Sufami Turbo) */

static const char *const rom_exts[] = { ".sfc", ".smc", ".fig", ".swc", ".bs", ".st", NULL };

static char s_err[256];
static char s_base[512];	/* chemin du jeu sans extension (.srm, .st0...) */
static char s_name[512];	/* nom affiché */
static char s_srm_path[600];
static int s_loaded;

/* options du cœur réglées dans le menu, propres à chaque jeu (<jeu>.cfg) :
 * clé du cœur, nom dans le menu, valeurs du cœur, valeurs affichées */
struct game_opt {
	const char *key;		/* option du cœur (libretro_core_options.h) */
	const char *cfg;		/* clé dans <jeu>.cfg */
	const char *label;
	int def;			/* valeur d'origine (indice) */
	const char *const *values;
	const char *const *names;
	int restart;			/* il faut relancer le jeu pour l'appliquer */
};
/* key == NULL : réglage de l'affichage (recadrage), pas une option du cœur */

static const char *const oc_values[] = { "disabled", "light", "compatible", "max", NULL };
static const char *const oc_names[] = { "Off", "Light", "Compatible", "Max (unsafe)", NULL };
static const char *const fx_values[] = { "50%", "60%", "70%", "80%", "90%", "100%", "150%",
	"200%", "250%", "300%", "350%", "400%", "450%", "500%", NULL };
static const char *const flicker_values[] = { "disabled", "enabled", NULL };
static const char *const flicker_names[] = { "Off", "On", NULL };
static const char *const blend_values[] = { "disabled", "merge", "blur", NULL };
static const char *const blend_names[] = { "Off", "Merge", "Blur", NULL };
static const char *const region_values[] = { "auto", "ntsc", "pal", NULL };
static const char *const region_names[] = { "Auto", "NTSC (60 Hz)", "PAL (50 Hz)", NULL };
/* recadrage haut / bas séparés : beaucoup de jeux n'ont une bande noire
 * que d'un côté (Captain Commando : en haut seulement) */
static const char *const cropv_values[] = { "0", "4", "8", "12", "16", "20", "24", "28",
	"32", "36", "40", "44", "48", NULL };
static const char *const cropv_names[] = { "Off", "4 lines", "8 lines", "12 lines", "16 lines",
	"20 lines", "24 lines", "28 lines", "32 lines", "36 lines", "40 lines", "44 lines",
	"48 lines", NULL };
static const char *const croph_values[] = { "0", "8", NULL };
static const char *const croph_names[] = { "Off", "8 pixels", NULL };

static const struct game_opt game_opts[LR_OPT_COUNT] = {
	[LR_OPT_OVERCLOCK] = { "snes9x_overclock_cycles", "overclock", "CPU overclock",
			       0, oc_values, oc_names, 0 },
	[LR_OPT_SUPERFX]   = { "snes9x_overclock_superfx", "superfx", "SuperFX clock",
			       5, fx_values, fx_values, 0 },
	[LR_OPT_FLICKER]   = { "snes9x_reduce_sprite_flicker", "flicker", "Reduce flickering",
			       0, flicker_values, flicker_names, 0 },
	[LR_OPT_BLEND]     = { "snes9x_hires_blend", "hires_blend", "Hires blend",
			       0, blend_values, blend_names, 0 },
	[LR_OPT_REGION]    = { "snes9x_region", "region", "Region",
			       0, region_values, region_names, 1 },
	[LR_OPT_CROP_TOP]  = { NULL, "crop_top", "Crop top",
			       0, cropv_values, cropv_names, 0 },
	[LR_OPT_CROP_BOTTOM] = { NULL, "crop_bottom", "Crop bottom",
			       0, cropv_values, cropv_names, 0 },
	[LR_OPT_CROP_H]    = { NULL, "crop_h", "Crop left/right",
			       0, croph_values, croph_names, 0 },
};

/* interpolation de la puce son : réglage commun (g_config.interp) */
static const char *const interp_values[] = { "gaussian", "cubic", "sinc", "linear", "none", NULL };
static const char *const interp_names[] = { "Gaussian (console)", "Cubic", "Sinc", "Linear", "None", NULL };

static int s_opt[LR_OPT_COUNT];		/* valeur de chaque option (indice) */
static int s_opt_update;		/* à relire par le cœur (retro_run) */
static int s_opt_dirty;			/* à écrire dans <jeu>.cfg */
static char s_path[800];		/* jeu chargé (pour le relancer) */
static double s_fps = 60.0, s_acc;	/* images par seconde du jeu (PAL : 50) */
static unsigned char *s_rom;
static double s_in_rate = 32040.0;

/* ---------------------------------------------------------------------- */
/* Messages du cœur                                                        */
/* ---------------------------------------------------------------------- */

static void lr_log(enum retro_log_level level, const char *fmt, ...)
{
	va_list ap;

	if (level < RETRO_LOG_INFO)
		return;
	printf("snes9x: ");
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

static bool lr_environment(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;

	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
		*(const char **)data = SYSTEM_DIR;
		return true;

	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = NULL;	/* à côté du jeu */
		return false;

	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = lr_log;
		return true;

	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		/* options du cœur : celles du menu ; les autres gardent leur
		 * valeur par défaut */
		struct retro_variable *var = data;
		int i;

		if (var->key == NULL)
			return false;
		if (strcmp(var->key, "snes9x_audio_interpolation") == 0) {
			int v = g_config.interp;

			var->value = interp_values[v >= 0 && v < LR_INTERP_COUNT ? v : 0];
			return true;
		}
		for (i = 0; i < LR_OPT_COUNT; i++)
			if (game_opts[i].key && strcmp(var->key, game_opts[i].key) == 0) {
				var->value = game_opts[i].values[s_opt[i]];
				return true;
			}
		return false;
	}

	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = s_opt_update != 0;
		s_opt_update = 0;
		return true;

	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;

	case RETRO_ENVIRONMENT_SET_GEOMETRY:
	case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
	case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
	case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
	case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
		return true;		/* pris note, rien à faire */

	default:
		return false;		/* options, etc. : valeurs par défaut du cœur */
	}
}

/* ---------------------------------------------------------------------- */
/* Image                                                                   */
/* ---------------------------------------------------------------------- */

static const void *s_last_frame;
static unsigned s_last_w, s_last_h;
static size_t s_last_pitch;

static void lr_video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (data != NULL) {
		s_last_frame = data;
		s_last_w = w;
		s_last_h = h;
		s_last_pitch = pitch;
	}
	if (s_last_frame == NULL)
		return;

	/* NULL = même image qu'avant (le cœur n'a rien redessiné) */
	vc4_video_flip(s_last_frame, s_last_w, s_last_h, s_last_pitch / 2,
		       g_config.filter, g_config.aspect);
}

/* ---------------------------------------------------------------------- */
/* Son : 32 040 Hz -> 48 000 Hz                                            */
/* ---------------------------------------------------------------------- */

#define IN_MAX	4096		/* échantillons stéréo d'entrée par image (~534) */
#define OUT_MAX	8192

/*
 * Conversion par filtre sinc fenêtré (Kaiser), 16 points, 512 phases : bien
 * plus propre que l'interpolation linéaire (pas de repliement audible dans
 * les aigus). ~1,5 million de multiplications par seconde : négligeable.
 */
#define TAPS	16
#define HALF	(TAPS / 2)
#define PHASES	512
#define CUTOFF	0.92		/* fréquence de coupure / Nyquist d'entrée (16 kHz) */
#define KAISER	7.0

static float s_coef[PHASES + 1][TAPS];
static int s_coef_ready;

static double bessel_i0(double x)
{
	double sum = 1.0, term = 1.0;
	int k;

	for (k = 1; k < 30; k++) {
		term *= (x / (2 * k)) * (x / (2 * k));
		sum += term;
	}
	return sum;
}

static void resampler_init(void)
{
	int p, t;

	for (p = 0; p <= PHASES; p++) {
		double frac = (double)p / PHASES, sum = 0;

		for (t = 0; t < TAPS; t++) {
			/* distance au point de sortie, en échantillons d'entrée */
			double x = (t - (HALF - 1)) - frac, r = x / HALF, w, c;

			w = fabs(r) >= 1.0 ? 0.0 :
			    bessel_i0(KAISER * sqrt(1.0 - r * r)) / bessel_i0(KAISER);
			c = x == 0.0 ? 1.0 : sin(M_PI * CUTOFF * x) / (M_PI * CUTOFF * x);
			s_coef[p][t] = (float)(c * w);
			sum += c * w;
		}
		for (t = 0; t < TAPS; t++)	/* gain 1 pour chaque phase */
			s_coef[p][t] = (float)(s_coef[p][t] / sum);
	}
	s_coef_ready = 1;
}

/* entrée : TAPS échantillons gardés de l'image précédente + celle-ci */
static int16_t s_in[(IN_MAX + TAPS) * 2];
static int s_in_count = TAPS;		/* les TAPS premiers : historique */
static int16_t s_out[OUT_MAX * 2];
static double s_pos = HALF - 1;		/* position de lecture dans s_in */

static void resampler_reset(void)
{
	memset(s_in, 0, sizeof(s_in));
	s_in_count = TAPS;
	s_pos = HALF - 1;
}

static size_t lr_audio_batch(const int16_t *data, size_t frames)
{
	size_t n = frames;

	if (s_in_count + (int)n > IN_MAX + TAPS)
		n = IN_MAX + TAPS - s_in_count;
	memcpy(&s_in[s_in_count * 2], data, n * 2 * sizeof(int16_t));
	s_in_count += n;
	return frames;
}

static void lr_audio_sample(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };

	lr_audio_batch(s, 1);
}

static int16_t clip16(float v)
{
	return v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int16_t)v;
}

/* fin d'image : convertit ce que le cœur a produit et l'envoie */
static void audio_flush(void)
{
	/* file de la carte son visée : ~50 ms */
	const int target = CIRCLE_SOUND_RATE / 20;
	double step, adjust;
	int queued, out = 0, keep;

	if (s_in_count <= TAPS)
		return;
	if (!s_coef_ready)
		resampler_init();

	/* trop pleine : on ralentit un peu la lecture (pas = entrée/sortie) ;
	 * trop vide : on accélère ; au plus 0,5 % (inaudible) */
	queued = circle_sound_queued();
	adjust = (double)(queued - target) / target * 0.005;
	if (adjust > 0.005)  adjust = 0.005;
	if (adjust < -0.005) adjust = -0.005;
	step = s_in_rate / CIRCLE_SOUND_RATE * (1.0 + adjust);

	/* sortie à la position s_pos : points s_pos-7 .. s_pos+8 */
	while ((int)s_pos + HALF < s_in_count && out < OUT_MAX) {
		int i = (int)s_pos, t;
		const float *c = s_coef[(int)((s_pos - i) * PHASES + 0.5)];
		const int16_t *x = &s_in[(i - (HALF - 1)) * 2];
		float l = 0, r = 0;

		for (t = 0; t < TAPS; t++) {
			l += c[t] * x[t * 2];
			r += c[t] * x[t * 2 + 1];
		}
		s_out[out * 2]     = clip16(l);
		s_out[out * 2 + 1] = clip16(r);
		out++;
		s_pos += step;
	}

	/* garde les TAPS derniers échantillons pour l'image suivante */
	keep = s_in_count - TAPS;
	memmove(s_in, &s_in[keep * 2], TAPS * 2 * sizeof(int16_t));
	s_in_count = TAPS;
	s_pos -= keep;

	if (out > 0)
		circle_sound_write(s_out, out * 2 * sizeof(int16_t));
}

/* ---------------------------------------------------------------------- */
/* Manettes                                                                */
/* ---------------------------------------------------------------------- */

static unsigned s_pad[2];

static void lr_input_poll(void)
{
	s_pad[0] = gamepad_read(0);
	s_pad[1] = gamepad_read(1);
}

static int16_t lr_input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
	static const unsigned map[16] = {
		[RETRO_DEVICE_ID_JOYPAD_B]      = PAD_B,
		[RETRO_DEVICE_ID_JOYPAD_Y]      = PAD_Y,
		[RETRO_DEVICE_ID_JOYPAD_SELECT] = PAD_SELECT,
		[RETRO_DEVICE_ID_JOYPAD_START]  = PAD_START,
		[RETRO_DEVICE_ID_JOYPAD_UP]     = PAD_UP,
		[RETRO_DEVICE_ID_JOYPAD_DOWN]   = PAD_DOWN,
		[RETRO_DEVICE_ID_JOYPAD_LEFT]   = PAD_LEFT,
		[RETRO_DEVICE_ID_JOYPAD_RIGHT]  = PAD_RIGHT,
		[RETRO_DEVICE_ID_JOYPAD_A]      = PAD_A,
		[RETRO_DEVICE_ID_JOYPAD_X]      = PAD_X,
		[RETRO_DEVICE_ID_JOYPAD_L]      = PAD_L,
		[RETRO_DEVICE_ID_JOYPAD_R]      = PAD_R,
	};

	(void)index;
	if (port > 1 || (device & RETRO_DEVICE_MASK) != RETRO_DEVICE_JOYPAD || id >= 16)
		return 0;
	return (s_pad[port] & map[id]) ? 1 : 0;
}

/* ---------------------------------------------------------------------- */
/* SRAM                                                                    */
/* ---------------------------------------------------------------------- */

static void srm_load(void)
{
	void *data = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size_t size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
	FILE *f;

	if (data == NULL || size == 0)
		return;
	f = fopen(s_srm_path, "rb");
	if (f == NULL)
		return;
	if (fread(data, 1, size, f) > 0)
		printf("lr: SRAM loaded from %s\n", s_srm_path);
	fclose(f);
}

static void srm_save(void)
{
	void *data = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size_t size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
	FILE *f;

	if (data == NULL || size == 0)
		return;
	f = fopen(s_srm_path, "wb");
	if (f == NULL) {
		printf("lr: cannot write %s\n", s_srm_path);
		return;
	}
	fwrite(data, 1, size, f);
	fclose(f);
	printf("lr: SRAM saved to %s (%u bytes)\n", s_srm_path, (unsigned)size);
}

/* ---------------------------------------------------------------------- */
/* Interface                                                               */
/* ---------------------------------------------------------------------- */

const char *lr_error(void)
{
	return s_err;
}

int lr_init(void)
{
	struct retro_system_info info;

	retro_set_environment(lr_environment);
	retro_set_video_refresh(lr_video);
	retro_set_audio_sample(lr_audio_sample);
	retro_set_audio_sample_batch(lr_audio_batch);
	retro_set_input_poll(lr_input_poll);
	retro_set_input_state(lr_input_state);
	retro_init();

	retro_get_system_info(&info);
	printf("lr: core %s %s\n", info.library_name, info.library_version);
	return 0;
}

/* lit tout le fichier (le cœur veut la ROM en mémoire). Le tampon fait au
 * moins 64 Ko, complété de zéros : retro_load_game() lit l'en-tête BS-X à
 * 0xFFC0 même dans une ROM plus petite (homebrew, démos de test). */
#define ROM_MIN_ALLOC	0x10000

static unsigned char *read_file(const char *path, long *size)
{
	unsigned char *buf;
	FILE *f = fopen(path, "rb");

	if (f == NULL)
		return NULL;
	fseek(f, 0, SEEK_END);
	*size = ftell(f);
	fseek(f, 0, SEEK_SET);
	buf = calloc(*size > ROM_MIN_ALLOC ? *size : ROM_MIN_ALLOC, 1);
	if (buf && fread(buf, 1, *size, f) != (size_t)*size) {
		free(buf);
		buf = NULL;
	}
	fclose(f);
	return buf;
}

static int has_ext(const char *path, const char *ext)
{
	size_t n = strlen(path), e = strlen(ext);

	return n >= e && strcasecmp(path + n - e, ext) == 0;
}

/* ---------------------------------------------------------------------- */
/* Overclock de la console émulée (par jeu : <jeu>.cfg)                    */
/* ---------------------------------------------------------------------- */

static void opt_path(char *out, size_t size)
{
	snprintf(out, size, "%s.cfg", s_base);
}

static int opt_count(int opt)
{
	int n = 0;

	while (game_opts[opt].values[n])
		n++;
	return n;
}

/* recadrage du jeu -> affichage */
static void apply_crop(void)
{
	int t = atoi(cropv_values[s_opt[LR_OPT_CROP_TOP]]);
	int b = atoi(cropv_values[s_opt[LR_OPT_CROP_BOTTOM]]);
	int h = atoi(croph_values[s_opt[LR_OPT_CROP_H]]);

	vc4_video_set_crop(h, h, t, b);
}

static void opt_load(void)
{
	char path[600], line[96];
	FILE *f;
	int i, v;

	for (i = 0; i < LR_OPT_COUNT; i++)
		s_opt[i] = game_opts[i].def;
	opt_path(path, sizeof(path));
	f = fopen(path, "r");
	while (f && fgets(line, sizeof(line), f)) {
		char *eq = strchr(line, '='), *end;

		if (eq == NULL)
			continue;
		*eq++ = 0;
		end = eq + strcspn(eq, "\r\n");
		*end = 0;
		for (i = 0; i < LR_OPT_COUNT; i++)
			if (strcmp(line, game_opts[i].cfg) == 0)
				for (v = 0; game_opts[i].values[v]; v++)
					if (strcmp(eq, game_opts[i].values[v]) == 0)
						s_opt[i] = v;
	}
	if (f)
		fclose(f);
	s_opt_update = 1;
	s_opt_dirty = 0;
	apply_crop();
}

int lr_save_options(void)
{
	char path[600];
	FILE *f;
	int i, changed = 0;

	if (!s_loaded || !s_opt_dirty)
		return 0;
	opt_path(path, sizeof(path));
	for (i = 0; i < LR_OPT_COUNT; i++)
		if (s_opt[i] != game_opts[i].def)
			changed = 1;
	/* réglages d'origine : pas de fichier */
	if (!changed) {
		remove(path);
		s_opt_dirty = 0;
		return 0;
	}
	f = fopen(path, "w");
	if (f == NULL)
		return -1;
	for (i = 0; i < LR_OPT_COUNT; i++)
		if (s_opt[i] != game_opts[i].def)
			fprintf(f, "%s=%s\n", game_opts[i].cfg, game_opts[i].values[s_opt[i]]);
	fclose(f);
	s_opt_dirty = 0;
	return 0;
}

const char *lr_opt_label(int opt)
{
	return opt >= 0 && opt < LR_OPT_COUNT ? game_opts[opt].label : "";
}

const char *lr_opt_name(int opt)
{
	return opt >= 0 && opt < LR_OPT_COUNT ? game_opts[opt].names[s_opt[opt]] : "";
}

int lr_opt_needs_restart(int opt)
{
	return opt >= 0 && opt < LR_OPT_COUNT && game_opts[opt].restart;
}

int lr_opt_get(int opt)
{
	return opt >= 0 && opt < LR_OPT_COUNT ? s_opt[opt] : 0;
}

/* valeur suivante / précédente ; boucle sauf pour la Super FX (500 %
 * juste après 50 % serait une mauvaise surprise) */
void lr_opt_step(int opt, int dir)
{
	int n, v;

	if (opt < 0 || opt >= LR_OPT_COUNT)
		return;
	n = opt_count(opt);
	v = s_opt[opt] + dir;
	if (opt == LR_OPT_SUPERFX)
		v = v < 0 ? 0 : v >= n ? n - 1 : v;
	else
		v = (v + n) % n;
	if (v == s_opt[opt])
		return;
	s_opt[opt] = v;
	s_opt_dirty = 1;
	if (game_opts[opt].key == NULL)
		apply_crop();
	if (!game_opts[opt].restart)
		s_opt_update = 1;
}

const char *lr_interp_name(int v)
{
	return interp_names[v >= 0 && v < LR_INTERP_COUNT ? v : 0];
}

void lr_options_changed(void)
{
	s_opt_update = 1;
}

/* relance le jeu (option qui ne s'applique qu'au chargement : région) */
int lr_restart(void)
{
	char path[800];

	if (!s_loaded)
		return -1;
	lr_save_options();
	snprintf(path, sizeof(path), "%s", s_path);
	return lr_load(path);
}

int lr_load(const char *path)
{
	struct retro_game_info game;
	struct retro_system_av_info av;
	static char game_path[800];
	const char *slash;
	char *dot;
	long size = 0;

	if (s_loaded)
		lr_unload();

	/* chemin sans extension : sauvegardes à côté du jeu (ou du .zip) */
	if (path != s_path)
		snprintf(s_path, sizeof(s_path), "%s", path);
	snprintf(s_base, sizeof(s_base), "%s", path);
	dot = strrchr(s_base, '.');
	if (dot && strchr(dot, '/') == NULL)
		*dot = 0;
	slash = strrchr(s_base, '/');
	snprintf(s_name, sizeof(s_name), "%s", slash ? slash + 1 : s_base);

	if (has_ext(path, ".zip")) {
		char inner[256];

		s_rom = zip_extract_first(path, rom_exts, ROM_MIN_ALLOC, &size,
					  inner, sizeof(inner));
		if (s_rom == NULL) {
			snprintf(s_err, sizeof(s_err), "No readable SNES game in %s", path);
			return -1;
		}
		/* le cœur déduit le type de cartouche du nom : celui de l'archive */
		snprintf(game_path, sizeof(game_path), "%.*s%s",
			 (int)(slash ? slash - s_base + 1 : 0), s_base, inner);
	} else {
		s_rom = read_file(path, &size);
		if (s_rom == NULL) {
			snprintf(s_err, sizeof(s_err), "Cannot read: %s", path);
			return -1;
		}
		snprintf(game_path, sizeof(game_path), "%s", path);
	}

	/* overclock de ce jeu : lu avant retro_load_game(), qui demande les
	 * options au cœur */
	opt_load();

	memset(&game, 0, sizeof(game));
	game.path = game_path;
	game.data = s_rom;
	game.size = size;
	if (!retro_load_game(&game)) {
		snprintf(s_err, sizeof(s_err), "Unrecognized game: %s", path);
		free(s_rom);
		s_rom = NULL;
		return -1;
	}
	s_loaded = 1;

	retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
	retro_set_controller_port_device(1, RETRO_DEVICE_JOYPAD);

	retro_get_system_av_info(&av);
	s_in_rate = av.timing.sample_rate > 0 ? av.timing.sample_rate : 32040.0;
	s_fps = av.timing.fps > 0 ? av.timing.fps : 60.0;
	s_acc = 0;
	printf("lr: %s loaded, %ux%u, %.3f fps, %.0f Hz\n", path,
	       av.geometry.base_width, av.geometry.base_height,
	       av.timing.fps, av.timing.sample_rate);

	/* sauvegarde : même nom que le jeu, extension .srm */
	snprintf(s_srm_path, sizeof(s_srm_path), "%s.srm", s_base);
	srm_load();

	s_last_frame = NULL;
	resampler_reset();
	circle_sound_start(2);
	vc4_video_set_vsync(1);
	return 0;
}

void lr_run_frame(void)
{
	/* jeu PAL (50 images/s) sur un écran à 60 Hz : une image sur six est
	 * affichée deux fois, pour garder la bonne vitesse (jeu et son) */
	if (s_fps < 55.0) {
		s_acc += s_fps / 60.0;
		if (s_acc < 1.0) {
			lr_video(NULL, 0, 0, 0);	/* même image, synchro verticale */
			return;
		}
		s_acc -= 1.0;
	}
	retro_run();
	audio_flush();
}

int lr_is_loaded(void)
{
	return s_loaded;
}

const char *lr_game_name(void)
{
	return s_name;
}

void lr_reset(void)
{
	if (s_loaded)
		retro_reset();
}

static void state_path(int slot, char *out, size_t size)
{
	snprintf(out, size, "%s.st%d", s_base, slot);
}

int lr_state_exists(int slot)
{
	char path[600];
	FILE *f;

	state_path(slot, path, sizeof(path));
	f = fopen(path, "rb");
	if (f)
		fclose(f);
	return f != NULL;
}

int lr_save_state(int slot)
{
	char path[600];
	size_t size;
	void *buf;
	FILE *f;
	int ok;

	if (!s_loaded)
		return -1;
	size = retro_serialize_size();
	buf = malloc(size ? size : 1);
	if (buf == NULL || !retro_serialize(buf, size)) {
		free(buf);
		return -1;
	}
	state_path(slot, path, sizeof(path));
	f = fopen(path, "wb");
	ok = f && fwrite(buf, 1, size, f) == size;
	if (f)
		fclose(f);
	free(buf);
	printf("lr: state %d %s %s (%u bytes)\n", slot, ok ? "saved to" : "NOT saved to",
	       path, (unsigned)size);
	return ok ? 0 : -1;
}

int lr_load_state(int slot)
{
	char path[600];
	long size = 0;
	unsigned char *buf;
	int ok;

	if (!s_loaded)
		return -1;
	state_path(slot, path, sizeof(path));
	buf = read_file(path, &size);
	if (buf == NULL)
		return -1;
	ok = retro_unserialize(buf, size);
	free(buf);
	printf("lr: state %d %s %s\n", slot, ok ? "loaded from" : "NOT loaded from", path);
	return ok ? 0 : -1;
}

void lr_unload(void)
{
	if (!s_loaded)
		return;
	srm_save();
	retro_unload_game();
	free(s_rom);
	s_rom = NULL;
	s_loaded = 0;
	s_last_frame = NULL;
}
