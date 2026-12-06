/*
 * ui.c - dessin 2D par le GPU pour le frontend
 *
 * Un seul shader : texture x couleur, avec transparence. Les textures
 * "alpha seul" (police) prennent la couleur demandée. Les sommets sont
 * envoyés depuis la mémoire de l'ARM (pas de VBO) : quelques dizaines de
 * rectangles par image, c'est largement suffisant.
 *
 * PNG : stb_image ; police : stb_truetype (Sean Barrett, domaine public).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include "ui.h"
#include "vc4_video.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG		/* jaquettes des scrapers, souvent en JPG */
#define STBI_NO_SIMD
#define STBI_NO_HDR
#define STBI_NO_LINEAR
/* pas de variables "thread_local" : sous Circle (bare-metal), le registre
 * de thread n'est pas initialisé, et y accéder plantait (Data abort) */
#define STBI_NO_THREAD_LOCALS
/* mémoire : malloc sur le cœur 0, zone réservée sur le cœur des jaquettes
 * (bgload.c) : la bibliothèque C n'est pas prévue pour deux cœurs à la fois */
#define STBI_MALLOC(sz)		img_malloc(sz)
#define STBI_REALLOC(p, sz)	img_realloc(p, sz)
#define STBI_FREE(p)		img_free(p)
#include "bgload.h"
#include "stb/stb_image.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"

/* ---------------------------------------------------------------------- */

static int    s_w, s_h;
static float  s_xs = 1.0f;
static GLuint s_prog, s_white, s_vbo;
static GLint  s_attr_pos, s_attr_tex, s_unif_color, s_unif_alpha_only;

/* police : caractères 32..255 (ASCII + Latin-1) */
#define FIRST_CHAR	32
#define NUM_CHARS	224
/* en plus du Latin-1 : œ Œ, apostrophe et guillemets typographiques, tirets,
 * points de suspension, euro (fréquents dans les noms des gamelist.xml) */
static int s_extra[] = { 0x152, 0x153, 0x2013, 0x2014, 0x2018, 0x2019, 0x201C,
			 0x201D, 0x2026, 0x20AC };
#define NUM_EXTRA	(int)(sizeof(s_extra) / sizeof(s_extra[0]))
#define NUM_GLYPHS	(NUM_CHARS + NUM_EXTRA)
#define ATLAS_W		1024
#define ATLAS_H		1024

static struct {
	GLuint tex;
	stbtt_packedchar chars[NUM_GLYPHS];
	float ascent, height;		/* en pixels */
	int ok;
} s_font[UI_FONT_COUNT];

static const char s_vs[] =
	"attribute vec2 a_pos;\n"
	"attribute vec2 a_tex;\n"
	"varying vec2 v_tex;\n"
	"void main()\n"
	"{\n"
	"	v_tex = a_tex;\n"
	"	gl_Position = vec4(a_pos, 0.0, 1.0);\n"
	"}\n";

static const char s_fs[] =
	"precision mediump float;\n"
	"varying vec2 v_tex;\n"
	"uniform sampler2D u_tex;\n"
	"uniform vec4 u_color;\n"
	"uniform float u_alpha_only;\n"
	"void main()\n"
	"{\n"
	"	vec4 t = texture2D(u_tex, v_tex);\n"
	"	gl_FragColor = mix(t, vec4(1.0, 1.0, 1.0, t.a), u_alpha_only) * u_color;\n"
	"}\n";

static GLuint compile(GLenum type, const char *src)
{
	GLuint sh = glCreateShader(type);
	GLint ok = 0;

	glShaderSource(sh, 1, &src, NULL);
	glCompileShader(sh);
	glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[256];
		glGetShaderInfoLog(sh, sizeof(log), NULL, log);
		printf("ui: shader error: %s\n", log);
		return 0;
	}
	return sh;
}

int ui_init(void)
{
	GLuint vs, fs;
	GLint ok = 0;
	static const uint32_t white = 0xffffffff;

	if (!vc4_video_ready())
		return -1;

	s_w = vc4_video_width();
	s_h = vc4_video_height();

	vs = compile(GL_VERTEX_SHADER, s_vs);
	fs = compile(GL_FRAGMENT_SHADER, s_fs);
	if (!vs || !fs)
		return -1;

	s_prog = glCreateProgram();
	glAttachShader(s_prog, vs);
	glAttachShader(s_prog, fs);
	glLinkProgram(s_prog);
	glGetProgramiv(s_prog, GL_LINK_STATUS, &ok);
	if (!ok) {
		printf("ui: link error\n");
		return -1;
	}
	s_attr_pos = glGetAttribLocation(s_prog, "a_pos");
	s_attr_tex = glGetAttribLocation(s_prog, "a_tex");
	s_unif_color = glGetUniformLocation(s_prog, "u_color");
	s_unif_alpha_only = glGetUniformLocation(s_prog, "u_alpha_only");
	glUseProgram(s_prog);
	glUniform1i(glGetUniformLocation(s_prog, "u_tex"), 0);

	glGenBuffers(1, &s_vbo);

	/* texture blanche 1x1 pour les rectangles pleins */
	glGenTextures(1, &s_white);
	glBindTexture(GL_TEXTURE_2D, s_white);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

	printf("ui: ready, %dx%d\n", s_w, s_h);
	return glGetError() == GL_NO_ERROR ? 0 : -1;
}

int ui_width(void)  { return s_w; }
int ui_height(void) { return s_h; }
void ui_set_xscale(float xs) { s_xs = xs; }
float ui_xscale(void) { return s_xs; }

/* ---------------------------------------------------------------------- */
/* Textures                                                               */
/* ---------------------------------------------------------------------- */

static GLuint upload(const void *pixels, int w, int h, GLenum format)
{
	GLuint id;

	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_2D, id);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, format, GL_UNSIGNED_BYTE, pixels);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 2);	/* valeur attendue par vc4_video.c */
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	return id;
}

/* réduction par un facteur entier (moyenne des pixels) */
static unsigned char *shrink(const unsigned char *src, int w, int h, int f, int *ow, int *oh)
{
	int nw = w / f, nh = h / f, x, y, i, j, c;
	unsigned char *dst = img_malloc((size_t)nw * nh * 4);

	if (dst == NULL)
		return NULL;
	for (y = 0; y < nh; y++)
		for (x = 0; x < nw; x++)
			for (c = 0; c < 4; c++) {
				unsigned sum = 0;
				for (j = 0; j < f; j++)
					for (i = 0; i < f; i++)
						sum += src[(((y * f + j) * w) + x * f + i) * 4 + c];
				dst[(y * nw + x) * 4 + c] = sum / (f * f);
			}
	*ow = nw;
	*oh = nh;
	return dst;
}

/* PNG en mémoire -> pixels RGBA, réduits si plus grands que max_size.
 * Utilisable depuis n'importe quel cœur (pas d'OpenGL). */
unsigned char *ui_decode_png(const unsigned char *data, int len, int max_size,
			     int *pw, int *ph)
{
	unsigned char *pix, *small;
	int w, h, n;

	pix = stbi_load_from_memory(data, len, &w, &h, &n, 4);
	if (pix == NULL)
		return NULL;

	if (max_size > 0 && (w > max_size || h > max_size)) {
		int big = w > h ? w : h;
		int f = (big + max_size - 1) / max_size;
		small = shrink(pix, w, h, f, &w, &h);
		stbi_image_free(pix);
		pix = small;
		if (pix == NULL)
			return NULL;
	}
	*pw = w;
	*ph = h;
	return pix;
}

/* pixels RGBA -> texture (cœur 0 seulement) */
void ui_upload_rgba(ui_tex *tex, const unsigned char *pix, int w, int h)
{
	tex->id = upload(pix, w, h, GL_RGBA);
	tex->w = w;
	tex->h = h;
}

int ui_load_png(const char *path, ui_tex *tex, int max_size)
{
	unsigned char *pix, *small = NULL;
	int w, h, n;

	memset(tex, 0, sizeof(*tex));
	pix = stbi_load(path, &w, &h, &n, 4);
	if (pix == NULL)
		return -1;

	if (max_size > 0 && (w > max_size || h > max_size)) {
		int big = w > h ? w : h;
		int f = (big + max_size - 1) / max_size;
		small = shrink(pix, w, h, f, &w, &h);
		if (small == NULL) {
			stbi_image_free(pix);
			return -1;
		}
	}

	tex->id = upload(small ? small : pix, w, h, GL_RGBA);
	tex->w = w;
	tex->h = h;
	img_free(small);
	stbi_image_free(pix);
	return 0;
}

void ui_free(ui_tex *tex)
{
	if (tex->id)
		glDeleteTextures(1, (GLuint *)&tex->id);
	memset(tex, 0, sizeof(*tex));
}

/* ---------------------------------------------------------------------- */
/* Police                                                                 */
/* ---------------------------------------------------------------------- */

int ui_font_load(const char *ttf_path, float title_px, float small_px)
{
	float sizes[UI_FONT_COUNT] = { title_px, small_px, small_px * 2.0f / 3.0f };
	unsigned char *ttf, *atlas;
	stbtt_fontinfo info;
	long len;
	FILE *f;
	int i;

	f = fopen(ttf_path, "rb");
	if (f == NULL) {
		printf("ui: %s not found\n", ttf_path);
		return -1;
	}
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	ttf = malloc(len);
	if (ttf == NULL || fread(ttf, 1, len, f) != (size_t)len) {
		fclose(f);
		free(ttf);
		return -1;
	}
	fclose(f);

	atlas = malloc(ATLAS_W * ATLAS_H);
	if (atlas == NULL || !stbtt_InitFont(&info, ttf, stbtt_GetFontOffsetForIndex(ttf, 0))) {
		free(ttf);
		free(atlas);
		return -1;
	}

	for (i = 0; i < UI_FONT_COUNT; i++) {
		int asc, desc, gap;
		float scale;
		stbtt_pack_context pc;
		stbtt_pack_range ranges[2];

		if (s_font[i].tex)
			glDeleteTextures(1, &s_font[i].tex);
		memset(atlas, 0, ATLAS_W * ATLAS_H);
		memset(ranges, 0, sizeof(ranges));
		ranges[0].font_size = sizes[i];
		ranges[0].first_unicode_codepoint_in_range = FIRST_CHAR;
		ranges[0].num_chars = NUM_CHARS;
		ranges[0].chardata_for_range = s_font[i].chars;
		ranges[1].font_size = sizes[i];
		ranges[1].array_of_unicode_codepoints = s_extra;
		ranges[1].num_chars = NUM_EXTRA;
		ranges[1].chardata_for_range = s_font[i].chars + NUM_CHARS;
		if (!stbtt_PackBegin(&pc, atlas, ATLAS_W, ATLAS_H, 0, 1, NULL)) {
			free(atlas);
			free(ttf);
			return -1;
		}
		stbtt_PackFontRanges(&pc, ttf, 0, ranges, 2);
		stbtt_PackEnd(&pc);
		s_font[i].tex = upload(atlas, ATLAS_W, ATLAS_H, GL_ALPHA);

		/* même échelle que stbtt_PackFontRanges (hauteur ascent - descent) */
		scale = stbtt_ScaleForPixelHeight(&info, sizes[i]);
		stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
		s_font[i].ascent = asc * scale;
		s_font[i].height = (asc - desc) * scale;
		s_font[i].ok = 1;
	}

	free(atlas);
	free(ttf);
	return 0;
}

float ui_font_height(int font)
{
	return s_font[font].height;
}

/* ---------------------------------------------------------------------- */
/* Dessin                                                                 */
/* ---------------------------------------------------------------------- */

#define NX(x) ((x) * 2.0f / s_w - 1.0f)
#define NY(y) (1.0f - (y) * 2.0f / s_h)

static void set_color(unsigned rgb, float alpha, int alpha_only)
{
	glUniform4f(s_unif_color, ((rgb >> 16) & 0xff) / 255.0f, ((rgb >> 8) & 0xff) / 255.0f,
		    (rgb & 0xff) / 255.0f, alpha);
	glUniform1f(s_unif_alpha_only, alpha_only ? 1.0f : 0.0f);
}

/* sommets envoyés dans un VBO à chaque dessin (plus sûr que les tableaux
 * en mémoire de l'ARM avec le pilote du VideoCore IV) */
static void draw(const GLfloat *v, int count)
{
	glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
	glBufferData(GL_ARRAY_BUFFER, count * 4 * sizeof(GLfloat), v, GL_STREAM_DRAW);
	glVertexAttribPointer(s_attr_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), (void *)0);
	glVertexAttribPointer(s_attr_tex, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat),
			      (void *)(2 * sizeof(GLfloat)));
	glDrawArrays(GL_TRIANGLES, 0, count);
}

/* rectangle (2 triangles) dans le tableau de sommets */
static GLfloat *quad(GLfloat *v, float x0, float y0, float x1, float y1,
		     float u0, float v0, float u1, float v1)
{
	const GLfloat q[24] = {
		NX(x0), NY(y0), u0, v0,  NX(x1), NY(y0), u1, v0,  NX(x0), NY(y1), u0, v1,
		NX(x1), NY(y0), u1, v0,  NX(x1), NY(y1), u1, v1,  NX(x0), NY(y1), u0, v1,
	};
	memcpy(v, q, sizeof(q));
	return v + 24;
}

void ui_begin(float r, float g, float b)
{
	glUseProgram(s_prog);
	glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
	glEnableVertexAttribArray(s_attr_pos);
	glEnableVertexAttribArray(s_attr_tex);
	glActiveTexture(GL_TEXTURE0);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glViewport(0, 0, s_w, s_h);
	glClearColor(r, g, b, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);
}

void ui_end(void)
{
	glDisable(GL_BLEND);
	vc4_video_swap();
}

void ui_image(const ui_tex *tex, float x, float y, float w, float h, float alpha)
{
	GLfloat v[24];

	if (tex == NULL || !tex->id || alpha <= 0.0f)
		return;
	glBindTexture(GL_TEXTURE_2D, tex->id);
	set_color(0xffffff, alpha, 0);
	quad(v, x, y, x + w, y + h, 0, 0, 1, 1);
	draw(v, 6);
}

void ui_image_cover(const ui_tex *tex, float alpha)
{
	GLfloat v[24];
	float img, scr, u0 = 0, v0 = 0, u1 = 1, v1 = 1;

	if (tex == NULL || !tex->id)
		return;

	/* garde les proportions de l'image : on rogne ce qui dépasse */
	img = (float)tex->w / tex->h;
	scr = (float)s_w / s_xs / s_h;
	if (img > scr) {
		float k = scr / img;
		u0 = (1 - k) / 2;
		u1 = 1 - u0;
	} else {
		float k = img / scr;
		v0 = (1 - k) / 2;
		v1 = 1 - v0;
	}

	glBindTexture(GL_TEXTURE_2D, tex->id);
	set_color(0xffffff, alpha, 0);
	quad(v, 0, 0, s_w, s_h, u0, v0, u1, v1);
	draw(v, 6);
}

void ui_rect(float x, float y, float w, float h, unsigned rgb, float alpha)
{
	GLfloat v[24];

	glBindTexture(GL_TEXTURE_2D, s_white);
	set_color(rgb, alpha, 0);
	quad(v, x, y, x + w, y + h, 0, 0, 1, 1);
	draw(v, 6);
}

/* caractère UTF-8 suivant -> code (0 en fin de chaîne) */
static unsigned next_char(const char **p)
{
	const unsigned char *s = (const unsigned char *)*p;
	unsigned c = *s;

	if (c == 0)
		return 0;
	if (c < 0x80) {
		*p += 1;
		return c;
	}
	if ((c & 0xe0) == 0xc0 && s[1]) {
		*p += 2;
		return ((c & 0x1f) << 6) | (s[1] & 0x3f);
	}
	if ((c & 0xf0) == 0xe0 && s[1] && s[2]) {
		*p += 3;
		return ((c & 0x0f) << 12) | ((s[1] & 0x3f) << 6) | (s[2] & 0x3f);
	}
	if ((c & 0xf8) == 0xf0 && s[1] && s[2] && s[3]) {
		*p += 4;
		return '?';
	}
	*p += 1;	/* octet isolé : Latin-1 direct */
	return c;
}

static int glyph_index(unsigned c)
{
	int i;

	if (c >= FIRST_CHAR && c < FIRST_CHAR + NUM_CHARS)
		return c - FIRST_CHAR;
	for (i = 0; i < NUM_EXTRA; i++)
		if ((unsigned)s_extra[i] == c)
			return NUM_CHARS + i;
	return '?' - FIRST_CHAR;	/* autres caractères (ex. japonais) */
}

float ui_text_width(int font, const char *utf8)
{
	float w = 0;
	unsigned c;

	if (!s_font[font].ok || utf8 == NULL)
		return 0;
	while ((c = next_char(&utf8)) != 0)
		w += s_font[font].chars[glyph_index(c)].xadvance;
	return w * s_xs;
}

/* dessine au plus max_bytes octets de la chaîne */
static float text_n(int font, float x, float y, const char *utf8, size_t max_bytes,
		    unsigned rgb, float alpha)
{
	static GLfloat v[24 * 128];
	const char *start = utf8;
	float px = 0, py, x0 = x;
	int n = 0;
	unsigned c;

	if (!s_font[font].ok || utf8 == NULL || alpha <= 0.0f)
		return 0;

	/* y = milieu de la ligne -> ligne de base ; positions arrondies au pixel
	 * (police pixel : lettres nettes) */
	py = (float)(int)(y - s_font[font].height / 2 + s_font[font].ascent + 0.5f);
	x0 = (float)(int)(x0 + 0.5f);

	glBindTexture(GL_TEXTURE_2D, s_font[font].tex);
	set_color(rgb, alpha, 1);

	while ((size_t)(utf8 - start) < max_bytes && (c = next_char(&utf8)) != 0) {
		stbtt_aligned_quad q;
		float qx = 0, qy = 0;

		stbtt_GetPackedQuad(s_font[font].chars, ATLAS_W, ATLAS_H, glyph_index(c),
				    &qx, &qy, &q, 0);
		/* qx = avance du caractère ; quad relatif à (0, 0) */
		quad(v + n * 24, x0 + (px + q.x0) * s_xs, py + q.y0,
		     x0 + (px + q.x1) * s_xs, py + q.y1, q.s0, q.t0, q.s1, q.t1);
		px += qx;
		if (++n == 128) {
			draw(v, n * 6);
			n = 0;
		}
	}
	if (n)
		draw(v, n * 6);
	return px * s_xs;
}

float ui_text(int font, float x, float y, const char *utf8, unsigned rgb, float alpha)
{
	return text_n(font, x, y, utf8, (size_t)-1, rgb, alpha);
}

float ui_text_fit(int font, float x, float y, const char *utf8, float max_w,
		   unsigned rgb, float alpha)
{
	const char *p = utf8, *last_fit = utf8;
	float w = 0, dots;
	unsigned c;

	if (ui_text_width(font, utf8) <= max_w)
		return ui_text(font, x, y, utf8, rgb, alpha);

	/* trop long : on garde ce qui tient avec "..." */
	dots = ui_text_width(font, "...");
	while ((c = next_char(&p)) != 0) {
		w += s_font[font].chars[glyph_index(c)].xadvance * s_xs;
		if (w + dots > max_w)
			break;
		last_fit = p;
	}
	w = text_n(font, x, y, utf8, (size_t)(last_fit - utf8), rgb, alpha);
	return w + ui_text(font, x + w, y, "...", rgb, alpha);
}
