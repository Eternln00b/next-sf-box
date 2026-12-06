/*
 * splash.c - écran de démarrage (FE_DIR splash.png) dans le framebuffer
 *
 * Affiché dès que la carte SD est montée, et jusqu'à l'apparition du
 * frontend (la couche du GPU reste transparente jusqu'à sa première image).
 * Appelé tôt : pas encore de stdio, donc lecture avec FatFs.
 */
#include <stdlib.h>
#include <string.h>
#include <fatfs/ff.h>

#include "ui.h"

#include "os_paths.h"
#define SPLASH_FILE	FE_DIR "splash.png"

int splash_show(void *fb, unsigned fw, unsigned fh, unsigned pitch_bytes)
{
	FIL fil;
	UINT got;
	FSIZE_t size;
	unsigned char *data, *pix;
	int iw, ih;
	unsigned x, y;
	unsigned long sx, sy, ox, oy;	/* virgule fixe 16.16 */

	if (f_open(&fil, SPLASH_FILE, FA_READ) != FR_OK)
		return -1;
	size = f_size(&fil);
	data = malloc(size);
	if (data == NULL || f_read(&fil, data, size, &got) != FR_OK || got != size) {
		free(data);
		f_close(&fil);
		return -1;
	}
	f_close(&fil);

	pix = ui_decode_png(data, (int)size, 0, &iw, &ih);
	free(data);
	if (pix == NULL)
		return -1;

	/* remplit l'écran en gardant les proportions (on rogne ce qui dépasse) */
	if ((unsigned long)iw * fh > (unsigned long)ih * fw) {
		sy = ((unsigned long)ih << 16) / fh;
		sx = sy;
		oy = 0;
		ox = (((unsigned long)iw << 16) - sx * fw) / 2;
	} else {
		sx = ((unsigned long)iw << 16) / fw;
		sy = sx;
		ox = 0;
		oy = (((unsigned long)ih << 16) - sy * fh) / 2;
	}

	/* interpolation bilinéaire, RGBA -> RGB565 */
	for (y = 0; y < fh; y++) {
		unsigned short *dst = (unsigned short *)((unsigned char *)fb + y * pitch_bytes);
		unsigned long fy = oy + y * sy;
		unsigned y0 = fy >> 16, y1 = y0 + 1 < (unsigned)ih ? y0 + 1 : y0;
		unsigned wy = (fy >> 8) & 0xff;
		const unsigned char *r0 = pix + (size_t)y0 * iw * 4, *r1 = pix + (size_t)y1 * iw * 4;

		for (x = 0; x < fw; x++) {
			unsigned long fx = ox + x * sx;
			unsigned x0 = fx >> 16, x1 = x0 + 1 < (unsigned)iw ? x0 + 1 : x0;
			unsigned wx = (fx >> 8) & 0xff, c[3], i;

			for (i = 0; i < 3; i++) {
				unsigned top = r0[x0 * 4 + i] * (256 - wx) + r0[x1 * 4 + i] * wx;
				unsigned bot = r1[x0 * 4 + i] * (256 - wx) + r1[x1 * 4 + i] * wx;
				c[i] = (top * (256 - wy) + bot * wy) >> 16;
			}
			dst[x] = ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3);
		}
	}

	free(pix);
	return 0;
}
