/*
 * bgload.c - jaquettes chargées et décodées en arrière-plan
 *
 * Deux "ouvriers", chacun sur son cœur (Pi 2 / 3) :
 *   BG_CURRENT  (cœur 2) : la jaquette du jeu choisi
 *   BG_PREFETCH (cœur 3) : celles du jeu précédent et du suivant, à l'avance
 * Chacun a sa "boîte aux lettres" :
 *   cœur 0 : écrit la demande (chemins, id), passe l'état à REQUESTED, SEV
 *   ouvrier : lit le fichier (FatFs), décode (stb_image), passe à DONE
 *   cœur 0 : envoie les pixels au GPU, passe l'état à IDLE
 * Les ouvriers n'utilisent ni malloc ni la bibliothèque C (pas prévues pour
 * plusieurs cœurs) : chacun a sa zone mémoire, réservée au démarrage. FatFs
 * n'est pas prévu pour deux cœurs à la fois non plus : la lecture des
 * fichiers est protégée par un verrou entre les deux ouvriers (le cœur 0,
 * lui, attend qu'ils aient fini avant de toucher aux fichiers).
 *
 * Pi 1 : seul BG_CURRENT existe, et le travail est fait tout de suite.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fatfs/ff.h>

#include "bgload.h"
#include "ui.h"
#include "circle_os.h"

#if defined(__arm__) && __ARM_ARCH >= 7
#define DMB()	__asm__ volatile ("dmb" ::: "memory")
#define SEV()	__asm__ volatile ("dsb\n\tsev" ::: "memory")
#define WFE()	__asm__ volatile ("wfe" ::: "memory")
#elif defined(__arm__)	/* Pi 1 (ARMv6) : un seul cœur, barrières par le CP15 */
#define DMB()	__asm__ volatile ("mcr p15, 0, %0, c7, c10, 5" :: "r" (0) : "memory")
#define SEV()	__asm__ volatile ("mcr p15, 0, %0, c7, c10, 4" :: "r" (0) : "memory")
#define WFE()	DMB()
#else	/* banc d'essai sur PC */
#define DMB()	__sync_synchronize()
#define SEV()	__sync_synchronize()
#define WFE()	__sync_synchronize()
#endif

enum { ST_IDLE, ST_REQUESTED, ST_WORKING, ST_DONE };

#define ARENA_SIZE	(48u << 20)	/* PNG 2000x2000 + décodage : large */

struct worker {
	volatile int state;
	char path[4096];		/* chemins candidats, séparés par '\n' */
	unsigned id;
	int max;
	const unsigned char *pix;
	int w, h;
	/* zone mémoire (allocation simple, remise à zéro à chaque image) */
	unsigned char *arena;
	size_t arena_used;
	/* prochaine demande, si la précédente est encore en cours */
	char next_path[4096];
	unsigned next_id;
	int next_max, has_next;
};

static struct worker s_w[BG_WORKERS];
static int s_multicore;
static volatile int s_fs_lock;		/* verrou FatFs entre les ouvriers */

/* ouvrier qui tourne sur le cœur appelant (NULL sur le cœur 0) */
static struct worker *this_worker(void)
{
	unsigned core = circle_this_core();

	if (core == 2)
		return &s_w[BG_CURRENT];
	if (core == 3)
		return &s_w[BG_PREFETCH];
	return NULL;
}

/* ---------------------------------------------------------------------- */
/* Mémoire pour stb_image                                                 */
/* ---------------------------------------------------------------------- */

static void *arena_alloc(struct worker *wk, size_t size)
{
	size_t *p;

	size = (size + sizeof(size_t) + 15) & ~(size_t)15;
	if (wk->arena == NULL || wk->arena_used + size > ARENA_SIZE)
		return NULL;
	p = (size_t *)(wk->arena + wk->arena_used);
	wk->arena_used += size;
	p[0] = size - sizeof(size_t);	/* place utile, pour realloc */
	return p + 1;
}

void *img_malloc(size_t size)
{
	struct worker *wk = this_worker();

	if (wk == NULL)
		return malloc(size);
	return arena_alloc(wk, size);
}

void *img_realloc(void *old, size_t size)
{
	struct worker *wk = this_worker();
	size_t old_size;
	void *p;

	if (wk == NULL)
		return realloc(old, size);
	if (old == NULL)
		return arena_alloc(wk, size);
	old_size = ((size_t *)old)[-1];
	if (size <= old_size)
		return old;
	p = arena_alloc(wk, size);
	if (p)
		memcpy(p, old, old_size);
	return p;
}

void img_free(void *p)
{
	if (this_worker() == NULL)
		free(p);
	/* zone d'un ouvrier : libérée en bloc à l'image suivante */
}

/* ---------------------------------------------------------------------- */
/* Lecture + décodage                                                     */
/* ---------------------------------------------------------------------- */

static void fs_lock(void)
{
	if (!s_multicore)
		return;
	while (__sync_lock_test_and_set(&s_fs_lock, 1))
		;
	DMB();
}

static void fs_unlock(void)
{
	if (!s_multicore)
		return;
	DMB();
	__sync_lock_release(&s_fs_lock);
}

/* lit tout le fichier avec FatFs (pas de stdio) */
static unsigned char *read_file(const char *path, int *len)
{
	FIL fil;
	UINT got;
	FSIZE_t size;
	unsigned char *buf = NULL;
	int ok = 0;

	fs_lock();
	if (f_open(&fil, path, FA_READ) == FR_OK) {
		size = f_size(&fil);
		buf = img_malloc(size);
		ok = buf != NULL && f_read(&fil, buf, size, &got) == FR_OK && got == size;
		f_close(&fil);
		*len = (int)size;
	}
	fs_unlock();

	if (!ok) {
		img_free(buf);
		return NULL;
	}
	return buf;
}

/* essaie les chemins candidats dans l'ordre ; le premier PNG lisible gagne */
static void do_job(struct worker *wk)
{
	char one[512];
	const char *p = wk->path;

	wk->pix = NULL;
	while (*p && wk->pix == NULL) {
		const char *nl = strchr(p, '\n');
		size_t n = nl ? (size_t)(nl - p) : strlen(p);
		unsigned char *data;
		int len = 0;

		if (n >= sizeof(one))
			n = sizeof(one) - 1;
		memcpy(one, p, n);
		one[n] = 0;
		p += n + (nl ? 1 : 0);

		wk->arena_used = 0;
		data = read_file(one, &len);
		if (data) {
			wk->pix = ui_decode_png(data, len, wk->max, &wk->w, &wk->h);
			img_free(data);	/* cœur 0 : free ; ouvrier : rien (zone) */
		}
	}
}

static void worker_loop(struct worker *wk)
{
	for (;;) {
		DMB();
		if (wk->state == ST_REQUESTED) {
			wk->state = ST_WORKING;
			DMB();
			do_job(wk);
			DMB();
			wk->state = ST_DONE;
			SEV();
		} else
			WFE();	/* réveillé par SEV ou par le flux d'événements */
	}
}

void circle_core2_main(void)
{
	worker_loop(&s_w[BG_CURRENT]);
}

void circle_core3_main(void)
{
	worker_loop(&s_w[BG_PREFETCH]);
}

/* ---------------------------------------------------------------------- */
/* Côté cœur 0                                                            */
/* ---------------------------------------------------------------------- */

void bgload_init(void)
{
	int i;

	s_multicore = circle_cores_available() >= 4;
	for (i = 0; s_multicore && i < BG_WORKERS; i++) {
		if (s_w[i].arena == NULL)
			s_w[i].arena = malloc(ARENA_SIZE);
		if (s_w[i].arena == NULL)
			s_multicore = 0;
	}
	printf("bgload: %s\n", s_multicore ? "boxart on core 2, prefetch on core 3"
					   : "boxart decoded on core 0, no prefetch");
}

int bgload_available(int worker)
{
	return worker == BG_CURRENT || s_multicore;
}

static void post(struct worker *wk, const char *path, unsigned id, int max_size)
{
	size_t n = strlen(path);

	if (n >= sizeof(wk->path))
		n = sizeof(wk->path) - 1;
	memmove(wk->path, path, n);
	wk->path[n] = 0;
	wk->id = id;
	wk->max = max_size;

	if (!s_multicore) {
		/* un seul cœur : tout de suite (img_malloc = malloc sur le cœur 0) */
		do_job(wk);
		wk->state = ST_DONE;
		return;
	}

	DMB();
	wk->state = ST_REQUESTED;
	SEV();
}

void bgload_request(int worker, const char *path, unsigned id, int max_size)
{
	struct worker *wk = &s_w[worker];

	if (!bgload_available(worker))
		return;
	if (wk->state == ST_IDLE) {
		wk->has_next = 0;
		post(wk, path, id, max_size);
		return;
	}
	/* déjà occupé : on garde la dernière demande pour plus tard */
	snprintf(wk->next_path, sizeof(wk->next_path), "%s", path);
	wk->next_id = id;
	wk->next_max = max_size;
	wk->has_next = 1;
}

int bgload_busy(int worker)
{
	DMB();
	return s_w[worker].state != ST_IDLE || s_w[worker].has_next;
}

int bgload_poll(int worker, unsigned *id, const unsigned char **pix, int *w, int *h)
{
	struct worker *wk = &s_w[worker];

	DMB();
	if (wk->state != ST_DONE)
		return 0;

	if (wk->has_next) {
		/* résultat périmé : on passe à la demande suivante */
		bgload_release(worker);
		return 0;
	}
	*id = wk->id;
	*pix = wk->pix;
	*w = wk->w;
	*h = wk->h;
	return 1;
}

void bgload_release(int worker)
{
	struct worker *wk = &s_w[worker];

	if (!s_multicore && wk->pix)
		free((void *)wk->pix);	/* sur le cœur 0, img_malloc = malloc */
	wk->pix = NULL;
	DMB();
	wk->state = ST_IDLE;

	if (wk->has_next) {
		wk->has_next = 0;
		post(wk, wk->next_path, wk->next_id, wk->next_max);
	}
}

void bgload_idle(void)
{
	int i;

	for (i = 0; i < BG_WORKERS; i++) {
		struct worker *wk = &s_w[i];

		DMB();
		while (wk->state == ST_REQUESTED || wk->state == ST_WORKING)
			DMB();
		wk->has_next = 0;
		if (wk->state == ST_DONE)
			bgload_release(i);
	}
}
