/*
 * zipfile.c - lecture d'un jeu dans une archive .zip
 *
 * Juste ce qu'il faut pour les ROM : on lit le répertoire central de
 * l'archive (à la fin du fichier), on prend le premier fichier dont
 * l'extension convient, puis on le décompresse :
 *   méthode 0 : stocké tel quel ;
 *   méthode 8 : deflate, décodé par stb_image (déjà présent pour les PNG
 *               du frontend : stbi_zlib_decode_noheader_buffer).
 * Pas de zip64 (archives de plus de 4 Go) ni de chiffrement.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "zipfile.h"

/* stb_image.h (implémentation dans ui.c) */
int stbi_zlib_decode_noheader_buffer(char *obuffer, int olen,
				     const char *ibuffer, int ilen);

static unsigned rd16(const unsigned char *p) { return p[0] | p[1] << 8; }
static unsigned rd32(const unsigned char *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

static int ext_ok(const char *name, const char *const *exts)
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

unsigned char *zip_extract_first(const char *zip_path, const char *const *exts,
				 long min_alloc, long *size,
				 char *name, int name_size)
{
	unsigned char *tail = NULL, *cdir = NULL, *comp = NULL, *out = NULL;
	unsigned char lh[30];
	long fsize, tail_len, pos;
	unsigned cd_size, cd_off, entries, i;
	FILE *f = fopen(zip_path, "rb");

	if (f == NULL)
		return NULL;
	fseek(f, 0, SEEK_END);
	fsize = ftell(f);

	/* fin du répertoire central : signature PK\5\6, dans les derniers
	 * 22 + 65535 octets (commentaire de l'archive) */
	tail_len = fsize < 22 + 65535 ? fsize : 22 + 65535;
	tail = malloc(tail_len);
	if (tail == NULL || fseek(f, fsize - tail_len, SEEK_SET) != 0
	    || fread(tail, 1, tail_len, f) != (size_t)tail_len)
		goto fail;
	for (pos = tail_len - 22; pos >= 0; pos--)
		if (rd32(tail + pos) == 0x06054b50)
			break;
	if (pos < 0)
		goto fail;
	entries = rd16(tail + pos + 10);
	cd_size = rd32(tail + pos + 12);
	cd_off = rd32(tail + pos + 16);
	if ((long)cd_off + (long)cd_size > fsize)
		goto fail;

	cdir = malloc(cd_size ? cd_size : 1);
	if (cdir == NULL || fseek(f, cd_off, SEEK_SET) != 0
	    || fread(cdir, 1, cd_size, f) != cd_size)
		goto fail;

	for (i = 0, pos = 0; i < entries && pos + 46 <= (long)cd_size; i++) {
		const unsigned char *e = cdir + pos;
		unsigned method, csize, usize, nlen, xlen, clen, loff;
		char fname[256];

		if (rd32(e) != 0x02014b50)
			break;
		method = rd16(e + 10);
		csize = rd32(e + 20);
		usize = rd32(e + 24);
		nlen = rd16(e + 28);
		xlen = rd16(e + 30);
		clen = rd16(e + 32);
		loff = rd32(e + 42);
		if (pos + 46 + nlen > cd_size)
			break;
		pos += 46 + nlen + xlen + clen;

		if (nlen >= sizeof(fname))
			continue;
		memcpy(fname, e + 46, nlen);
		fname[nlen] = 0;
		if (!ext_ok(fname, exts) || (method != 0 && method != 8)
		    || (rd16(e + 8) & 1))		/* chiffré */
			continue;

		/* en-tête local : sa propre longueur de nom et de champ extra */
		if (fseek(f, loff, SEEK_SET) != 0 || fread(lh, 1, 30, f) != 30
		    || rd32(lh) != 0x04034b50)
			goto fail;
		if (fseek(f, loff + 30 + rd16(lh + 26) + rd16(lh + 28), SEEK_SET) != 0)
			goto fail;

		out = calloc(usize > (unsigned long)min_alloc ? usize : (unsigned long)min_alloc, 1);
		if (out == NULL)
			goto fail;

		if (method == 0) {
			if (fread(out, 1, usize, f) != usize)
				goto fail;
		} else {
			comp = malloc(csize ? csize : 1);
			if (comp == NULL || fread(comp, 1, csize, f) != csize)
				goto fail;
			if (stbi_zlib_decode_noheader_buffer((char *)out, (int)usize,
							     (const char *)comp, (int)csize) != (int)usize)
				goto fail;
			free(comp);
			comp = NULL;
		}

		*size = usize;
		snprintf(name, name_size, "%s", strrchr(fname, '/') ? strrchr(fname, '/') + 1 : fname);
		free(tail);
		free(cdir);
		fclose(f);
		printf("zip: %s -> %s (%u bytes)\n", zip_path, name, usize);
		return out;
	}

fail:
	free(tail);
	free(cdir);
	free(comp);
	free(out);
	fclose(f);
	return NULL;
}
