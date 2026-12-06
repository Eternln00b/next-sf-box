/*
 * vc4_video.c - affichage par le GPU du Raspberry Pi (VideoCore IV)
 *
 * Même principe que libpicofe/gl.c (texture + rectangle), mais en OpenGL
 * ES 2.0 (shaders) au lieu d'ES 1.1, et avec Dispmanx/EGL de l'addon vc4
 * de Circle à la place de X11/SDL.
 *
 *   image du jeu (RGB565, ex. 256x224) --glTexSubImage2D--> texture 512x512
 *   --> rectangle centré, au format choisi (menu "Aspect ratio"),
 *       sur une surface EGL de la taille de l'écran HDMI (ex. 1920x1080)
 *
 * Filtrage (menu "Scaler type") : nearest, sharp-bilinear, bilinéaire.
 * Le sharp-bilinear (même idée que le shader "sharp-bilinear" de libretro) :
 * l'image est agrandie en pixels nets au plus grand facteur entier, et seul
 * le reste de l'agrandissement est lissé. Les pixels restent nets et ont
 * tous la même taille, même en 16:9 ou en plein écran.
 */
#include <stdio.h>
#include <string.h>

#include "bcm_host.h"
#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include "vc4_video.h"

/* texture : puissance de 2, assez grande pour toutes les images (SNES : jusqu'à 512x478)
 * (320x240 au plus, 320x480 pour le mode entrelacé) */
#define TEX_W	512
#define TEX_H	512
#define TEX_SIZE_STR	"512.0, 512.0"

static EGLDisplay s_display = EGL_NO_DISPLAY;
static EGLSurface s_surface = EGL_NO_SURFACE;
static EGLContext s_context = EGL_NO_CONTEXT;
static EGL_DISPMANX_WINDOW_T s_window;

static uint32_t s_screen_w, s_screen_h;
static GLuint s_program, s_texture, s_vbo;
static GLint  s_attr_pos, s_attr_tex;
static GLint  s_unif_imgsize, s_unif_imgmin, s_unif_prescale;
static int    s_vsync = -1;
static int    s_ready;
static int    s_debug_window;	/* mode diagnostic : image réduite en haut à droite */
static int    s_visible;	/* couche affichée (transparente avant la 1re image) */
static void   show_layer(void);

/* dernière géométrie dessinée (on ne recalcule le rectangle que si elle change) */
static int s_last_w, s_last_h, s_last_pp, s_last_filter = -1, s_last_aspect = -1;
static int s_out_w, s_out_h;	/* rectangle de l'image à l'écran, en pixels */
static int s_crop[4];		/* bords retirés : gauche, droite, haut, bas (pixels 256x224) */

static const char s_vertex_shader[] =
	"attribute vec2 a_pos;\n"
	"attribute vec2 a_tex;\n"
	"varying vec2 v_tex;\n"
	"void main()\n"
	"{\n"
	"	v_tex = a_tex;\n"
	"	gl_Position = vec4(a_pos, 0.0, 1.0);\n"
	"}\n";

/* v_tex : position dans l'image en texels ; u_imgsize : taille de l'image ;
 * u_imgmin : coin haut gauche de la partie gardée (recadrage) ;
 * u_prescale : facteur entier du sharp-bilinear, (1, 1) = bilinéaire normal.
 * Le clamp final garde l'échantillon dans l'image (pas de mélange avec le
 * reste de la texture). Le texte du shader doit rester en ASCII. */
static const char s_fragment_shader[] =
	"#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
	"precision highp float;\n"
	"#else\n"
	"precision mediump float;\n"
	"#endif\n"
	"varying vec2 v_tex;\n"
	"uniform sampler2D u_tex;\n"
	"uniform vec2 u_imgsize;\n"
	"uniform vec2 u_imgmin;\n"
	"uniform vec2 u_prescale;\n"
	"const vec2 texsize = vec2(" TEX_SIZE_STR ");\n"
	"void main()\n"
	"{\n"
	"	vec2 fl = floor(v_tex);\n"
	"	vec2 d = v_tex - fl - 0.5;\n"
	"	vec2 range = 0.5 - 0.5 / u_prescale;\n"
	"	vec2 f = (d - clamp(d, -range, range)) * u_prescale + 0.5;\n"
	"	vec2 t = clamp(fl + f, u_imgmin + 0.5, u_imgsize - 0.5);\n"
	"	gl_FragColor = texture2D(u_tex, t / texsize);\n"
	"}\n";

static int gl_error(const char *where)
{
	GLenum e = glGetError();
	if (e != GL_NO_ERROR) {
		printf("vc4: GL error 0x%x (%s)\n", e, where);
		return 1;
	}
	return 0;
}

static GLuint compile_shader(GLenum type, const char *source)
{
	GLuint shader = glCreateShader(type);
	GLint ok = 0;

	glShaderSource(shader, 1, &source, NULL);
	glCompileShader(shader);
	glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[256];
		glGetShaderInfoLog(shader, sizeof(log), NULL, log);
		printf("vc4: shader error: %s\n", log);
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

static int create_program(void)
{
	GLuint vs = compile_shader(GL_VERTEX_SHADER, s_vertex_shader);
	GLuint fs = compile_shader(GL_FRAGMENT_SHADER, s_fragment_shader);
	GLint ok = 0;

	if (vs == 0 || fs == 0)
		return -1;

	s_program = glCreateProgram();
	glAttachShader(s_program, vs);
	glAttachShader(s_program, fs);
	glLinkProgram(s_program);
	glGetProgramiv(s_program, GL_LINK_STATUS, &ok);
	if (!ok) {
		printf("vc4: shader link error\n");
		return -1;
	}

	s_attr_pos = glGetAttribLocation(s_program, "a_pos");
	s_attr_tex = glGetAttribLocation(s_program, "a_tex");
	glUseProgram(s_program);
	glUniform1i(glGetUniformLocation(s_program, "u_tex"), 0);
	s_unif_imgsize = glGetUniformLocation(s_program, "u_imgsize");
	s_unif_imgmin = glGetUniformLocation(s_program, "u_imgmin");
	s_unif_prescale = glGetUniformLocation(s_program, "u_prescale");

	return gl_error("program") ? -1 : 0;
}

/* couche Dispmanx plein écran, opaque, au-dessus du framebuffer de Circle */
static int create_window(void)
{
	DISPMANX_DISPLAY_HANDLE_T display;
	DISPMANX_UPDATE_HANDLE_T update;
	DISPMANX_ELEMENT_HANDLE_T element;
	VC_RECT_T dst, src;
	/* transparente au départ : l'écran de démarrage (framebuffer, en dessous)
	 * reste visible jusqu'à la première vraie image (vc4_video_show) */
	VC_DISPMANX_ALPHA_T alpha = { DISPMANX_FLAGS_ALPHA_FIXED_ALL_PIXELS,
				      s_debug_window ? 255 : 0, 0 };

	if (graphics_get_display_size(0, &s_screen_w, &s_screen_h) < 0) {
		printf("vc4: cannot get display size\n");
		return -1;
	}

	vc_dispmanx_rect_set(&dst, 0, 0, s_screen_w, s_screen_h);
	if (s_debug_window)	/* les messages de Circle restent lisibles à gauche */
		vc_dispmanx_rect_set(&dst, s_screen_w / 2, 0, s_screen_w / 2, s_screen_h / 2);
	vc_dispmanx_rect_set(&src, 0, 0, s_screen_w << 16, s_screen_h << 16);

	display = vc_dispmanx_display_open(0);	/* 0 = sortie principale (HDMI) */
	update = vc_dispmanx_update_start(0);
	element = vc_dispmanx_element_add(update, display, 1 /* couche */,
					  &dst, 0, &src, DISPMANX_PROTECTION_NONE,
					  &alpha, 0, DISPMANX_NO_ROTATE);
	vc_dispmanx_update_submit_sync(update);

	s_window.element = element;
	s_visible = s_debug_window;
	s_window.width = s_screen_w;
	s_window.height = s_screen_h;
	return 0;
}

void vc4_video_debug_window(int on)
{
	s_debug_window = on;
}

int vc4_video_init(void)
{
	static const EGLint config_attr[] = {
		EGL_RED_SIZE, 5, EGL_GREEN_SIZE, 6, EGL_BLUE_SIZE, 5,
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
		EGL_NONE
	};
	static const EGLint context_attr[] = {
		EGL_CONTEXT_CLIENT_VERSION, 2,
		EGL_NONE
	};
	EGLConfig config;
	EGLint num_config;

	bcm_host_init();

	if (create_window() != 0)
		return -1;
	printf("vc4: display %ux%u\n", (unsigned)s_screen_w, (unsigned)s_screen_h);

	s_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if (s_display == EGL_NO_DISPLAY || !eglInitialize(s_display, NULL, NULL)) {
		printf("vc4: eglInitialize failed\n");
		return -1;
	}

	if (!eglChooseConfig(s_display, config_attr, &config, 1, &num_config)
	    || num_config < 1) {
		printf("vc4: no EGL config\n");
		return -1;
	}

	eglBindAPI(EGL_OPENGL_ES_API);
	s_context = eglCreateContext(s_display, config, EGL_NO_CONTEXT, context_attr);
	if (s_context == EGL_NO_CONTEXT) {
		printf("vc4: eglCreateContext failed (0x%x)\n", (unsigned)eglGetError());
		return -1;
	}

	s_surface = eglCreateWindowSurface(s_display, config, &s_window, NULL);
	if (s_surface == EGL_NO_SURFACE) {
		printf("vc4: eglCreateWindowSurface failed (0x%x)\n", (unsigned)eglGetError());
		return -1;
	}

	if (!eglMakeCurrent(s_display, s_surface, s_surface, s_context)) {
		printf("vc4: eglMakeCurrent failed\n");
		return -1;
	}

	printf("vc4: %s, %s\n", (const char *)glGetString(GL_RENDERER),
	       (const char *)glGetString(GL_VERSION));

	if (create_program() != 0)
		return -1;

	/* texture RGB565 vide, remplie à chaque image par glTexSubImage2D */
	glGenTextures(1, &s_texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, s_texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, TEX_W, TEX_H, 0,
		     GL_RGB, GL_UNSIGNED_SHORT_5_6_5, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 2);

	/* 4 sommets (x, y, u, v), recalculés quand la taille de l'image change */
	glGenBuffers(1, &s_vbo);
	glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
	glBufferData(GL_ARRAY_BUFFER, 16 * sizeof(GLfloat), NULL, GL_DYNAMIC_DRAW);
	glVertexAttribPointer(s_attr_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), (void *)0);
	glVertexAttribPointer(s_attr_tex, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat),
			      (void *)(2 * sizeof(GLfloat)));
	glEnableVertexAttribArray(s_attr_pos);
	glEnableVertexAttribArray(s_attr_tex);

	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glViewport(0, 0, s_screen_w, s_screen_h);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

	if (gl_error("init"))
		return -1;

	s_ready = 1;
	vc4_video_set_vsync(1);
	vc4_video_clear();
	return 0;
}

/* format réel de l'écran : pixels carrés en HDMI, mais en composite
 * (720x480 NTSC, 720x576 PAL) l'image s'affiche en 4:3 */
static float screen_aspect(void)
{
	if (s_screen_w == 720 && (s_screen_h == 480 || s_screen_h == 576))
		return 4.0f / 3.0f;
	return (float)s_screen_w / s_screen_h;
}

/* rectangle de l'image à l'écran (format, centrage, agrandissement) */
static void update_geometry(int w, int h, int pitch_px, int filter, int aspect)
{
	float target, scr, fx, fy, u, v, px, py;
	GLfloat verts[16];
	int sx, sy;

	/* recadrage (bandes noires de certains jeux) : en pixels de l'image,
	 * doublés en haute résolution (512 de large, 448 de haut) */
	int kx = w >= 400 ? 2 : 1, ky = h >= 300 ? 2 : 1;
	int cl = s_crop[0] * kx, cr = s_crop[1] * kx, ct = s_crop[2] * ky, cb = s_crop[3] * ky;
	int ew, eh;
	float keep;

	if (w - cl - cr < 64)
		cl = cr = 0;
	if (h - ct - cb < 64)
		ct = cb = 0;
	ew = w - cl - cr;
	eh = h - ct - cb;
	keep = ((float)ew / w) / ((float)eh / h);	/* les pixels gardent leur forme */

	scr = screen_aspect();
	switch (aspect) {
	case VC4_ASPECT_4_3:	target = 4.0f / 3.0f * keep; break;
	case VC4_ASPECT_16_9:	target = 16.0f / 9.0f * keep; break;
	case VC4_ASPECT_FULL:	target = scr; break;
	case VC4_ASPECT_PIXEL:	/* pixels carrés : 256x224 -> 8:7 ; les modes
				 * haute résolution (512 de large, 448 de haut)
				 * comptent pour des demi-pixels */
		target = (float)(ew / kx) / (eh / ky);
		break;
	default:		/* format du jeu : 10:9 pour la Game Gear, 4:3 sinon */
		target = ((w == 160 && h == 144) ? 10.0f / 9.0f : 4.0f / 3.0f) * keep;
		break;
	}

	/* fx, fy : part de l'écran occupée (1 = toute la largeur/hauteur) */
	if (target <= scr) {
		fy = 1.0f;
		fx = target / scr;
	} else {
		fx = 1.0f;
		fy = scr / target;
	}

	/* nearest : hauteur multiple entier de l'image (lignes toutes égales),
	 * sauf en plein écran où l'on remplit quand même tout */
	if (filter == VC4_FILTER_NEAREST && aspect != VC4_ASPECT_FULL) {
		int f = (int)(fy * s_screen_h) / eh;
		if (f >= 1) {
			float k = (float)(eh * f) / (fy * s_screen_h);
			fx *= k;
			fy *= k;
		}
	}

	/* taille à l'écran en pixels, et facteurs entiers pour le sharp-bilinear */
	px = fx * s_screen_w;
	py = fy * s_screen_h;
	sx = (int)(px / ew);
	sy = (int)(py / eh);
	if (sx < 1) sx = 1;
	if (sy < 1) sy = 1;
	if (filter != VC4_FILTER_SHARP)
		sx = sy = 1;

	/* coordonnées OpenGL : -1..1, y vers le haut ; texture : en texels,
	 * la ligne 0 de l'image en haut */
	u = (float)(w - cr);
	v = (float)(h - cb);
	verts[0]  = -fx; verts[1]  =  fy; verts[2]  = cl; verts[3]  = ct;
	verts[4]  =  fx; verts[5]  =  fy; verts[6]  = u;  verts[7]  = ct;
	verts[8]  = -fx; verts[9]  = -fy; verts[10] = cl; verts[11] = v;
	verts[12] =  fx; verts[13] = -fy; verts[14] = u;  verts[15] = v;
	glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);

	glUniform2f(s_unif_imgsize, u, v);		/* bords de la partie gardée */
	glUniform2f(s_unif_imgmin, (float)cl, (float)ct);
	glUniform2f(s_unif_prescale, (float)sx, (float)sy);

	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
			filter == VC4_FILTER_NEAREST ? GL_NEAREST : GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
			filter == VC4_FILTER_NEAREST ? GL_NEAREST : GL_LINEAR);

	s_last_w = w;
	s_last_h = h;
	s_last_pp = pitch_px;
	s_last_filter = filter;
	s_last_aspect = aspect;
	s_out_w = (int)(px + 0.5f);
	s_out_h = (int)(py + 0.5f);
	printf("vc4: image %dx%d -> %dx%d, filter %d, aspect %d\n",
	       w, h, (int)(px + 0.5f), (int)(py + 0.5f), filter, aspect);
}

void vc4_video_flip(const uint16_t *src, int w, int h, int pitch_px,
		    int filter, int aspect)
{
	if (!s_ready || src == NULL || w <= 0 || h <= 0)
		return;
	if (w > TEX_W) w = TEX_W;
	if (h > TEX_H) h = TEX_H;
	if (pitch_px < w || pitch_px > TEX_W)
		pitch_px = w;

	if (filter < VC4_FILTER_NEAREST || filter > VC4_FILTER_BILINEAR)
		filter = VC4_FILTER_NEAREST;
	if (aspect < VC4_ASPECT_GAME || aspect > VC4_ASPECT_PIXEL)
		aspect = VC4_ASPECT_GAME;

	/* le frontend (ui.c) dessine avec ses propres réglages OpenGL :
	 * on remet les nôtres à chaque image (quelques appels, négligeable) */
	glUseProgram(s_program);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, s_texture);
	glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
	glVertexAttribPointer(s_attr_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), (void *)0);
	glVertexAttribPointer(s_attr_tex, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat),
			      (void *)(2 * sizeof(GLfloat)));
	glEnableVertexAttribArray(s_attr_pos);
	glEnableVertexAttribArray(s_attr_tex);
	glDisable(GL_BLEND);
	glViewport(0, 0, s_screen_w, s_screen_h);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

	if (w != s_last_w || h != s_last_h || pitch_px != s_last_pp
	    || filter != s_last_filter || aspect != s_last_aspect)
		update_geometry(w, h, pitch_px, filter, aspect);

	/* GLES 2 n'a pas de "row length" : on envoie les lignes entières
	 * (pitch_px pixels), seule la partie w x h est affichée */
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, pitch_px, h,
			GL_RGB, GL_UNSIGNED_SHORT_5_6_5, src);

	glClear(GL_COLOR_BUFFER_BIT);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	eglSwapBuffers(s_display, s_surface);
	show_layer();
}

/* rend la couche opaque, après la première image dessinée */
static void show_layer(void)
{
	DISPMANX_UPDATE_HANDLE_T update;

	if (s_visible)
		return;
	update = vc_dispmanx_update_start(0);
	vc_dispmanx_element_change_attributes(update, s_window.element, 1 << 1 /* opacité */,
					      0, 255, NULL, NULL, 0, DISPMANX_NO_ROTATE);
	vc_dispmanx_update_submit_sync(update);
	s_visible = 1;
}

void vc4_video_swap(void)
{
	if (s_ready) {
		eglSwapBuffers(s_display, s_surface);
		show_layer();
	}
}

int vc4_video_ready(void)
{
	return s_ready;
}

void vc4_video_clear(void)
{
	int i;

	if (!s_ready)
		return;

	/* tous les tampons de la surface (double/triple buffering) */
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	for (i = 0; i < 3; i++) {
		glClear(GL_COLOR_BUFFER_BIT);
		eglSwapBuffers(s_display, s_surface);
	}
}

void vc4_video_set_vsync(int on)
{
	on = !!on;
	if (!s_ready || on == s_vsync)
		return;

	eglSwapInterval(s_display, on);
	s_vsync = on;
}

void vc4_video_set_crop(int left, int right, int top, int bottom)
{
	if (left == s_crop[0] && right == s_crop[1] && top == s_crop[2] && bottom == s_crop[3])
		return;
	s_crop[0] = left;
	s_crop[1] = right;
	s_crop[2] = top;
	s_crop[3] = bottom;
	s_last_filter = -1;		/* géométrie recalculée à l'image suivante */
}

void vc4_video_geometry(int *img_w, int *img_h, int *out_x, int *out_y, int *out_w, int *out_h)
{
	*img_w = s_last_w;
	*img_h = s_last_h;
	*out_w = s_out_w;
	*out_h = s_out_h;
	*out_x = ((int)s_screen_w - s_out_w) / 2;
	*out_y = ((int)s_screen_h - s_out_h) / 2;
}

int vc4_video_width(void)
{
	return s_screen_w;
}

int vc4_video_height(void)
{
	return s_screen_h;
}
