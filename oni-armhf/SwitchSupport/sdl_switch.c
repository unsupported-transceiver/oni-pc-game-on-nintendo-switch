/*
 * sdl_switch.c -- the implementation of the SDL2 subset declared in
 * SwitchSupport/SDL2/SDL.h, for the Nintendo Switch (libnx32 + mesa32 EGL).
 *
 * Lets Oni's Platform_Linux files compile and run unchanged:
 *   - window: one fullscreen surface on libnx's default NWindow
 *   - GL:     EGL/GLES2 context on mesa32 (nouveau); gl4es sits above it
 *   - events: the gamepad is read each pump and translated into SDL
 *             keyboard/mouse events (see the mapping table below)
 *   - audio:  SDL_OpenAudioDevice callback model on a pump thread; output
 *             goes through the weak oni_audio_out_* hooks, which the port
 *             glue (oni_nx) implements over rt_audout (48 kHz stereo s16)
 *
 * Threading: like real SDL, the window/event/GL calls are main-thread only.
 * The keyboard-state array is plain bytes, read lock-free by the engine's
 * input interrupt thread (at worst one frame stale) -- same contract the
 * Linux backend documents.
 *
 * Control mapping (Oni defaults, BFW_LocalInput.c):
 *   left stick         -> W A S D            (move)
 *   dpad up            -> R                  (reload)
 *   dpad down          -> E                  (drop weapon)
 *   dpad right         -> F                  (punch)
 *   dpad left          -> V                  (lookmode)
 *   right stick        -> mouse              (look)
 *   A                  -> Enter + left mouse (confirm / punch)
 *   ZR                 -> left mouse         (punch / fire)
 *   B / ZL             -> right mouse        (kick / alt fire)
 *   X                  -> Left Control       (action)
 *   Y                  -> Space              (jump)
 *   L                  -> Q                  (swap / pick up weapon)
 *   R                  -> Left Shift         (crouch)
 *   L-stick click      -> CapsLock           (walk toggle)
 *   R-stick click      -> Tab                (hypo)
 *   +                  -> Escape             (menu / back)
 *   -                  -> F1                 (pause screen)
 */
#include "SDL2/SDL.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>

#include <switch.h>

#include <EGL/egl.h>

#include "gl4esinit.h"

extern void log_console_close(void);
extern Result rt_pad_setup(int max_players, int handheld);

/* gl4es lives in the same static library and resolves its GLES2 symbols
 * through mesa's eglGetProcAddress once a context is current. Defined
 * after the window state it reads, called from SDL_GL_MakeCurrent. */
static void oni_gl4es_late_init(void);

/* ============================================================ error state */
static char oni_sdl_error[256] = "";

static int oni_sdl_set_error(const char *msg)
{
	snprintf(oni_sdl_error, sizeof(oni_sdl_error), "%s", msg);
	return -1;
}

const char *SDL_GetError(void) { return oni_sdl_error; }

/* ============================================================ init flags  */
static Uint32 oni_sdl_init_flags = 0;

int SDL_InitSubSystem(Uint32 flags)
{
	oni_sdl_init_flags |= flags;
	return 0;
}

int SDL_Init(Uint32 flags)
{
	oni_sdl_init_flags |= flags;
	return 0;
}

Uint32 SDL_WasInit(Uint32 flags) { return oni_sdl_init_flags & flags; }

void SDL_Quit(void) { oni_sdl_init_flags = 0; }

/* ============================================================ window      */
struct SDL_Window {
	int w, h;
	Uint32 flags;
};

static SDL_Window oni_sdl_window = { 1280, 720, 0 };
static SDL_bool   oni_sdl_window_created = SDL_FALSE;

/* screen size: docked 1080p, handheld 720p (the vi layer scales either way) */
static void oni_sdl_native_size(int *w, int *h)
{
	if (appletGetOperationMode() == AppletOperationMode_Console) {
		*w = 1920; *h = 1080;
	} else {
		*w = 1280; *h = 720;
	}
}

SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, Uint32 flags)
{
	(void)title; (void)x; (void)y;
	oni_sdl_window.w     = w;
	oni_sdl_window.h     = h;
	oni_sdl_window.flags = flags;
	oni_sdl_window_created = SDL_TRUE;
	return &oni_sdl_window;
}

void SDL_DestroyWindow(SDL_Window *window)
{
	(void)window;
	oni_sdl_window_created = SDL_FALSE;
}

void SDL_GetWindowSize(SDL_Window *window, int *w, int *h)
{
	if (!window) { if (w) *w = 0; if (h) *h = 0; return; }
	if (w) *w = window->w;
	if (h) *h = window->h;
}

void SDL_SetWindowSize(SDL_Window *window, int w, int h);

int SDL_GetDesktopDisplayMode(int displayIndex, SDL_DisplayMode *mode)
{
	int w, h;
	(void)displayIndex;
	if (!mode) return oni_sdl_set_error("null mode");
	oni_sdl_native_size(&w, &h);
	mode->format = SDL_PIXELFORMAT_RGB888;
	mode->w = w; mode->h = h;
	mode->refresh_rate = 60;
	return 0;
}

/* candidate list mirrored from gl_sdl.c's desired_display_mode_list */
static const SDL_DisplayMode oni_sdl_modes[] = {
	{ SDL_PIXELFORMAT_RGB565,  640,  480, 60, NULL },
	{ SDL_PIXELFORMAT_RGB565,  800,  600, 60, NULL },
	{ SDL_PIXELFORMAT_RGB565, 1024,  768, 60, NULL },
	{ SDL_PIXELFORMAT_RGB565, 1152,  864, 60, NULL },
	{ SDL_PIXELFORMAT_RGB565, 1280,  720, 60, NULL },
	{ SDL_PIXELFORMAT_RGB888,  640,  480, 60, NULL },
	{ SDL_PIXELFORMAT_RGB888,  800,  600, 60, NULL },
	{ SDL_PIXELFORMAT_RGB888, 1024,  768, 60, NULL },
	{ SDL_PIXELFORMAT_RGB888, 1280,  720, 60, NULL },
	{ SDL_PIXELFORMAT_RGB888, 1920, 1080, 60, NULL },
};

int SDL_GetNumDisplayModes(int displayIndex)
{
	(void)displayIndex;
	return (int)(sizeof(oni_sdl_modes) / sizeof(oni_sdl_modes[0]));
}

int SDL_GetDisplayMode(int displayIndex, int modeIndex, SDL_DisplayMode *mode)
{
	(void)displayIndex;
	if (!mode || modeIndex < 0 || modeIndex >= SDL_GetNumDisplayModes(0))
		return oni_sdl_set_error("bad mode index");
	*mode = oni_sdl_modes[modeIndex];
	return 0;
}

const char *SDL_GetCurrentVideoDriver(void) { return "switch"; }

int SDL_ShowCursor(int toggle) { return toggle; }

/* ============================================================ EGL / GL    */
static int oni_sdl_gl_attr[9] = {
	8, 8, 8, 24, 1, 2, 0, SDL_GL_CONTEXT_PROFILE_ES, 0
};

int SDL_GL_SetAttribute(SDL_GLattr attr, int value)
{
	if (attr < 0 || attr >= (int)(sizeof(oni_sdl_gl_attr) / sizeof(int)))
		return oni_sdl_set_error("bad GL attr");
	oni_sdl_gl_attr[attr] = value;
	return 0;
}

typedef struct {
	EGLDisplay dpy;
	EGLConfig  cfg;
	EGLContext ctx;
	EGLSurface surf;
	int        surf_w, surf_h;
} OniGlState;

static OniGlState oni_gl = { EGL_NO_DISPLAY, NULL, EGL_NO_CONTEXT, EGL_NO_SURFACE, 0, 0 };
static int        oni_gl_swap_interval = 1;

static int  oni_gl4es_inited = 0;

static void oni_gl4es_fb_size(int *w, int *h)
{
	if (w) *w = oni_sdl_window.w;
	if (h) *h = oni_sdl_window.h;
}

static void oni_gl4es_late_init(void)
{
	if (oni_gl4es_inited)
		return;
	oni_gl4es_inited = 1;
	set_getprocaddress((void *(*)(const char *))eglGetProcAddress);
	set_getmainfbsize(oni_gl4es_fb_size);
	initialize_gl4es();
}

static int oni_egl_bootstrap(void)
{
	EGLint major, minor;
	EGLint cfg_attrs[32];
	int    n = 0;
	EGLint num_configs = 0;
	int    depth, r, g, b;

	if (oni_gl.dpy != EGL_NO_DISPLAY)
		return 0;

	depth = oni_sdl_gl_attr[SDL_GL_DEPTH_SIZE];
	if (depth == 16) { r = 5; g = 6; b = 5; }
	else             { r = 8; g = 8; b = 8; }

	oni_gl.dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if (oni_gl.dpy == EGL_NO_DISPLAY)
		return oni_sdl_set_error("eglGetDisplay failed");
	if (!eglInitialize(oni_gl.dpy, &major, &minor))
		return oni_sdl_set_error("eglInitialize failed");
	if (!eglBindAPI(EGL_OPENGL_ES_API))
		return oni_sdl_set_error("eglBindAPI(GLES) failed");

	cfg_attrs[n++] = EGL_SURFACE_TYPE;    cfg_attrs[n++] = EGL_WINDOW_BIT;
	cfg_attrs[n++] = EGL_RENDERABLE_TYPE; cfg_attrs[n++] = EGL_OPENGL_ES2_BIT;
	cfg_attrs[n++] = EGL_RED_SIZE;        cfg_attrs[n++] = r;
	cfg_attrs[n++] = EGL_GREEN_SIZE;      cfg_attrs[n++] = g;
	cfg_attrs[n++] = EGL_BLUE_SIZE;       cfg_attrs[n++] = b;
	cfg_attrs[n++] = EGL_ALPHA_SIZE;      cfg_attrs[n++] = (r == 8) ? 8 : 0;
	cfg_attrs[n++] = EGL_DEPTH_SIZE;      cfg_attrs[n++] = depth;
	cfg_attrs[n++] = EGL_STENCIL_SIZE;    cfg_attrs[n++] = 8;
	cfg_attrs[n++] = EGL_NONE;

	if (!eglChooseConfig(oni_gl.dpy, cfg_attrs, &oni_gl.cfg, 1, &num_configs) || num_configs < 1) {
		/* fall back to a bare 565/16 config */
		EGLint fb_attrs[] = {
			EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
			EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
			EGL_RED_SIZE, 5, EGL_GREEN_SIZE, 6, EGL_BLUE_SIZE, 5,
			EGL_DEPTH_SIZE, 16,
			EGL_NONE
		};
		if (!eglChooseConfig(oni_gl.dpy, fb_attrs, &oni_gl.cfg, 1, &num_configs) || num_configs < 1)
			return oni_sdl_set_error("eglChooseConfig failed");
	}

	return 0;
}

static EGLSurface oni_egl_make_surface(int w, int h)
{
	NWindow *win = nwindowGetDefault();
	EGLSurface surf;

	log_console_close();
	nwindowSetDimensions(win, (u32)w, (u32)h);
	nwindowSetCrop(win, 0, 0, (u32)w, (u32)h);
	nwindowSetSwapInterval(win, oni_gl_swap_interval);

	surf = eglCreateWindowSurface(oni_gl.dpy, oni_gl.cfg, (EGLNativeWindowType)win, NULL);
	return surf;
}

SDL_GLContext SDL_GL_CreateContext(SDL_Window *window)
{
	EGLint ctx_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	(void)window;

	if (oni_egl_bootstrap() != 0)
		return NULL;

	if (oni_gl.ctx != EGL_NO_CONTEXT)
		eglDestroyContext(oni_gl.dpy, oni_gl.ctx);
	oni_gl.ctx = eglCreateContext(oni_gl.dpy, oni_gl.cfg, EGL_NO_CONTEXT, ctx_attrs);
	if (oni_gl.ctx == EGL_NO_CONTEXT) {
		oni_sdl_set_error("eglCreateContext failed");
		return NULL;
	}
	return (SDL_GLContext)&oni_gl;
}

static int oni_egl_refresh_surface(void)
{
	int w = oni_sdl_window.w, h = oni_sdl_window.h;

	if (oni_gl.surf != EGL_NO_SURFACE && oni_gl.surf_w == w && oni_gl.surf_h == h)
		return 0;

	if (oni_gl.surf != EGL_NO_SURFACE) {
		eglMakeCurrent(oni_gl.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		eglDestroySurface(oni_gl.dpy, oni_gl.surf);
		oni_gl.surf = EGL_NO_SURFACE;
	}

	oni_gl.surf = oni_egl_make_surface(w, h);
	if (oni_gl.surf == EGL_NO_SURFACE)
		return oni_sdl_set_error("eglCreateWindowSurface failed");
	oni_gl.surf_w = w;
	oni_gl.surf_h = h;
	return 0;
}

int SDL_GL_MakeCurrent(SDL_Window *window, SDL_GLContext context)
{
	(void)window;

	if (context == NULL) {
		eglMakeCurrent(oni_gl.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		return 0;
	}
	if (oni_egl_refresh_surface() != 0)
		return -1;
	if (!eglMakeCurrent(oni_gl.dpy, oni_gl.surf, oni_gl.surf, oni_gl.ctx))
		return oni_sdl_set_error("eglMakeCurrent failed");
	oni_gl4es_late_init();
	return 0;
}

/* the port counts presented frames for the watchdog (weak: standalone OK) */
__attribute__((weak)) void oni_frame_presented(void) {}

void SDL_GL_SwapWindow(SDL_Window *window)
{
	(void)window;
	if (oni_gl.surf == EGL_NO_SURFACE)
		return;
	/* a pending resize takes effect at the next frame's present */
	if (oni_gl.surf_w != oni_sdl_window.w || oni_gl.surf_h != oni_sdl_window.h) {
		if (oni_egl_refresh_surface() == 0)
			eglMakeCurrent(oni_gl.dpy, oni_gl.surf, oni_gl.surf, oni_gl.ctx);
	}
	eglSwapBuffers(oni_gl.dpy, oni_gl.surf);
	oni_frame_presented();
}

int SDL_GL_SetSwapInterval(int interval)
{
	if (interval < 0) interval = 1;
	oni_gl_swap_interval = interval;
	nwindowSetSwapInterval(nwindowGetDefault(), interval);
	if (oni_gl.dpy != EGL_NO_DISPLAY)
		eglSwapInterval(oni_gl.dpy, interval);
	return 0;
}

void SDL_GL_DeleteContext(SDL_GLContext context)
{
	(void)context;
	if (oni_gl.dpy == EGL_NO_DISPLAY)
		return;
	eglMakeCurrent(oni_gl.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	if (oni_gl.surf != EGL_NO_SURFACE) { eglDestroySurface(oni_gl.dpy, oni_gl.surf); oni_gl.surf = EGL_NO_SURFACE; }
	if (oni_gl.ctx  != EGL_NO_CONTEXT) { eglDestroyContext(oni_gl.dpy, oni_gl.ctx);  oni_gl.ctx  = EGL_NO_CONTEXT; }
}

void *SDL_GL_GetProcAddress(const char *proc)
{
	void *p = (void *)eglGetProcAddress(proc);
	return p;
}

void SDL_SetWindowSize(SDL_Window *window, int w, int h)
{
	if (!window) return;
	window->w = w;
	window->h = h;
}

/* gamma: the Switch compositor has no gamma ramp; report identity and
 * accept sets silently (M3rSetGamma computes a ramp nobody applies) */
int SDL_GetWindowGammaRamp(SDL_Window *window, Uint16 *r, Uint16 *g, Uint16 *b)
{
	int i;
	(void)window;
	for (i = 0; i < 256; i++) {
		if (r) r[i] = (Uint16)(i * 257);
		if (g) g[i] = (Uint16)(i * 257);
		if (b) b[i] = (Uint16)(i * 257);
	}
	return 0;
}

int SDL_SetWindowGammaRamp(SDL_Window *window, const Uint16 *r, const Uint16 *g, const Uint16 *b)
{
	(void)window; (void)r; (void)g; (void)b;
	return 0;
}

/* ============================================================ input       */
#define ONI_SCAN_MAX 512

static Uint8     oni_key_state[ONI_SCAN_MAX];   /* by SDL_Scancode */
static SDL_Keymod oni_mod_state = KMOD_NONE;
static PadState  oni_pad;
static SDL_bool  oni_pad_ready = SDL_FALSE;

/* virtual mouse (absolute mode); relative mode accumulates raw deltas */
static float    oni_mouse_x = 640.0f, oni_mouse_y = 360.0f;
static float    oni_mouse_rel_x = 0.0f, oni_mouse_rel_y = 0.0f;
static SDL_bool oni_relative_mouse = SDL_FALSE;
static Uint32   oni_mouse_buttons = 0;

/* event ring buffer */
#define ONI_EVENT_CAP 128
static SDL_Event oni_events[ONI_EVENT_CAP];
static int       oni_ev_head = 0, oni_ev_tail = 0;

static void oni_ev_push(const SDL_Event *ev)
{
	int next = (oni_ev_head + 1) % ONI_EVENT_CAP;
	if (next == oni_ev_tail)
		return; /* full: drop (engine drains every frame) */
	oni_events[oni_ev_head] = *ev;
	oni_ev_head = next;
}

static void oni_push_key(SDL_Scancode sc, SDL_Keycode sym, int down)
{
	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
	ev.key.keysym.scancode = sc;
	ev.key.keysym.sym = sym;
	ev.key.keysym.mod = (Uint16)oni_mod_state;
	ev.key.repeat = 0;
	oni_ev_push(&ev);
}

static void oni_push_mouse_button(Uint8 button, int down)
{
	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
	ev.button.button = button;
	ev.button.x = (Sint32)oni_mouse_x;
	ev.button.y = (Sint32)oni_mouse_y;
	oni_ev_push(&ev);
}

/* ---- pad -> input mapping -------------------------------------------- */

typedef struct {
	u64           pad_mask;   /* HidNpadButton_* */
	SDL_Scancode  scancode;   /* keyboard key to emulate (UNKNOWN: none) */
	SDL_Keycode   keycode;    /* its SDL_Keycode (ASCII where printable) */
	Uint8         mouse_btn;  /* 0 none, else SDL_BUTTON_* */
	SDL_Keymod    mod;        /* modifier bit this key feeds, KMOD_NONE ok */
} OniPadMap;

static const OniPadMap oni_pad_map[] = {
	{ HidNpadButton_X,      SDL_SCANCODE_LCTRL,    SDLK_LCTRL,   0, KMOD_LCTRL  },
	{ HidNpadButton_Y,      SDL_SCANCODE_SPACE,    SDLK_SPACE,   0, KMOD_NONE   },
	{ HidNpadButton_L,      SDL_SCANCODE_Q,        (SDL_Keycode)'q', 0, KMOD_NONE },
	{ HidNpadButton_R,      SDL_SCANCODE_LSHIFT,   SDLK_LSHIFT,  0, KMOD_LSHIFT },
	{ HidNpadButton_StickL, SDL_SCANCODE_CAPSLOCK, SDLK_CAPSLOCK, 0, KMOD_NONE  },
	{ HidNpadButton_StickR, SDL_SCANCODE_TAB,      ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_TAB), 0, KMOD_NONE },
	{ HidNpadButton_Plus,   SDL_SCANCODE_ESCAPE,   SDLK_ESCAPE,  0, KMOD_NONE   },
	{ HidNpadButton_Minus,  SDL_SCANCODE_F1,       SDLK_F1,      0, KMOD_NONE   },
	{ HidNpadButton_Up,     SDL_SCANCODE_R,        (SDL_Keycode)'r', 0, KMOD_NONE },
	{ HidNpadButton_Down,   SDL_SCANCODE_E,        (SDL_Keycode)'e', 0, KMOD_NONE },
	{ HidNpadButton_Left,   SDL_SCANCODE_V,        (SDL_Keycode)'v', 0, KMOD_NONE },
	{ HidNpadButton_Right,  SDL_SCANCODE_F,        (SDL_Keycode)'f', 0, KMOD_NONE },
	{ HidNpadButton_A,      SDL_SCANCODE_RETURN,   SDLK_RETURN,  0, KMOD_NONE   },
	{ HidNpadButton_A,      SDL_SCANCODE_UNKNOWN,  0, SDL_BUTTON_LEFT,  KMOD_NONE },
	{ HidNpadButton_ZR,     SDL_SCANCODE_UNKNOWN,  0, SDL_BUTTON_LEFT,  KMOD_NONE },
	{ HidNpadButton_B,      SDL_SCANCODE_UNKNOWN,  0, SDL_BUTTON_RIGHT, KMOD_NONE },
	{ HidNpadButton_ZL,     SDL_SCANCODE_UNKNOWN,  0, SDL_BUTTON_RIGHT, KMOD_NONE },
};
#define ONI_PAD_MAP_LEN (sizeof(oni_pad_map) / sizeof(oni_pad_map[0]))

/* left stick -> WASD; per-key hysteresis state lives in oni_key_state */
typedef struct {
	u64          pad_mask;    /* no dpad here: it emits arrow keys above */
	SDL_Scancode scancode;
	SDL_Keycode  keycode;
	int          stick;       /* 0 left stick only, -1 not stick driven */
	float        ax, ay;      /* stick axis direction (unit) */
} OniStickKey;

static const OniStickKey oni_move_keys[] = {
	{ 0, SDL_SCANCODE_W, (SDL_Keycode)'w', 0,  0.0f,  1.0f },
	{ 0, SDL_SCANCODE_S, (SDL_Keycode)'s', 0,  0.0f, -1.0f },
	{ 0, SDL_SCANCODE_A, (SDL_Keycode)'a', 0, -1.0f,  0.0f },
	{ 0, SDL_SCANCODE_D, (SDL_Keycode)'d', 0,  1.0f,  0.0f },
};
#define ONI_MOVE_KEYS_LEN (sizeof(oni_move_keys) / sizeof(oni_move_keys[0]))

#define ONI_STICK_DOWN_THRESH 14000
#define ONI_STICK_UP_THRESH    9000
#define ONI_LOOK_DEADZONE      6000

static void oni_set_key(SDL_Scancode sc, SDL_Keycode sym, SDL_Keymod mod, int down)
{
	if (sc == SDL_SCANCODE_UNKNOWN || sc >= ONI_SCAN_MAX)
		return;
	if ((oni_key_state[sc] != 0) == (down != 0))
		return;
	oni_key_state[sc] = down ? 1 : 0;
	if (mod != KMOD_NONE) {
		if (down) oni_mod_state |= mod;
		else      oni_mod_state &= ~mod;
	}
	oni_push_key(sc, sym, down);
}

static void oni_input_pump(void)
{
	u64 down, up, held;
	float lx, ly, rx, ry;
	size_t i;

	if (!oni_pad_ready) {
		rt_pad_setup(1, 1);
		padInitializeDefault(&oni_pad);
		oni_pad_ready = SDL_TRUE;
	}

	padUpdate(&oni_pad);
	held = padGetButtons(&oni_pad);
	down = padGetButtonsDown(&oni_pad);
	up   = padGetButtonsUp(&oni_pad);

	/* mapped buttons */
	for (i = 0; i < ONI_PAD_MAP_LEN; i++) {
		const OniPadMap *m = &oni_pad_map[i];
		if (m->mouse_btn) {
			Uint32 bit = SDL_BUTTON(m->mouse_btn);
			if (down & m->pad_mask) {
				oni_mouse_buttons |= bit;
				oni_push_mouse_button(m->mouse_btn, 1);
			}
			if (up & m->pad_mask) {
				oni_mouse_buttons &= ~bit;
				oni_push_mouse_button(m->mouse_btn, 0);
			}
		} else {
			if (down & m->pad_mask) oni_set_key(m->scancode, m->keycode, m->mod, 1);
			if (up   & m->pad_mask) oni_set_key(m->scancode, m->keycode, m->mod, 0);
		}
	}

	/* movement keys: left stick with press/release hysteresis */
	{
		HidAnalogStickState ls = padGetStickPos(&oni_pad, 0);
		lx = (float)ls.x; ly = (float)ls.y;
		for (i = 0; i < ONI_MOVE_KEYS_LEN; i++) {
			const OniStickKey *k = &oni_move_keys[i];
			float proj = lx * k->ax + ly * k->ay; /* stick push along this key */
			int want = 0;

			if (held & k->pad_mask)
				want = 1;
			else if (oni_key_state[k->scancode])
				want = (proj > ONI_STICK_UP_THRESH);   /* release hysteresis */
			else
				want = (proj > ONI_STICK_DOWN_THRESH); /* press hysteresis   */

			/* dpad and stick drive the same key: never let the stick release
			   a key the dpad holds and vice versa */
			if (want || (held & k->pad_mask))
				oni_set_key(k->scancode, k->keycode, KMOD_NONE, 1);
			else
				oni_set_key(k->scancode, k->keycode, KMOD_NONE, 0);
		}
	}

	/* right stick -> mouse */
	{
		HidAnalogStickState rs = padGetStickPos(&oni_pad, 1);
		rx = (float)rs.x; ry = (float)rs.y;

		if (fabsf(rx) < ONI_LOOK_DEADZONE) rx = 0.0f;
		if (fabsf(ry) < ONI_LOOK_DEADZONE) ry = 0.0f;

		if (rx != 0.0f || ry != 0.0f) {
			float scale = oni_relative_mouse ? 0.4f : 0.0625f;
			float dx = rx / 32768.0f * scale;
			float dy = ry / 32768.0f * scale;
			SDL_Event ev;
			memset(&ev, 0, sizeof(ev));
			ev.type = SDL_MOUSEMOTION;

			if (oni_relative_mouse) {
				oni_mouse_rel_x += dx;
				oni_mouse_rel_y += dy;
				ev.motion.xrel = (Sint32)oni_mouse_rel_x;
				ev.motion.yrel = (Sint32)oni_mouse_rel_y;
				oni_mouse_rel_x -= ev.motion.xrel;
				oni_mouse_rel_y -= ev.motion.yrel;
				ev.motion.x = (Sint32)oni_mouse_x;
				ev.motion.y = (Sint32)oni_mouse_y;
			} else {
				oni_mouse_x += dx;
				oni_mouse_y -= dy;
				if (oni_mouse_x < 0) oni_mouse_x = 0;
				if (oni_mouse_y < 0) oni_mouse_y = 0;
				if (oni_mouse_x > oni_sdl_window.w - 1) oni_mouse_x = (float)(oni_sdl_window.w - 1);
				if (oni_mouse_y > oni_sdl_window.h - 1) oni_mouse_y = (float)(oni_sdl_window.h - 1);
				ev.motion.x = (Sint32)oni_mouse_x;
				ev.motion.y = (Sint32)oni_mouse_y;
			}
			oni_ev_push(&ev);
		}
	}
}

int SDL_PollEvent(SDL_Event *event)
{
	if (oni_ev_head == oni_ev_tail)
		oni_input_pump();   /* real SDL pumps inside PollEvent too */

	if (oni_ev_head == oni_ev_tail)
		return 0;

	if (event) {
		*event = oni_events[oni_ev_tail];
		oni_ev_tail = (oni_ev_tail + 1) % ONI_EVENT_CAP;
	}
	return 1;
}

void SDL_PumpEvents(void) { oni_input_pump(); }

const Uint8 *SDL_GetKeyboardState(int *numkeys)
{
	if (numkeys) *numkeys = ONI_SCAN_MAX;
	return oni_key_state;
}

SDL_Keymod SDL_GetModState(void) { return oni_mod_state; }

SDL_Scancode SDL_GetScancodeFromKey(SDL_Keycode key)
{
	if (key & ONI_SDLK_SCANCODE_MASK)
		return (SDL_Scancode)(key & ~ONI_SDLK_SCANCODE_MASK);
	/* printable ASCII -> scancode */
	if (key >= 'a' && key <= 'z') return (SDL_Scancode)(SDL_SCANCODE_A + (key - 'a'));
	if (key >= '0' && key <= '9') return (SDL_Scancode)(SDL_SCANCODE_0 + (key - '0'));
	switch (key) {
		case ' ':  return SDL_SCANCODE_SPACE;
		case '-':  return SDL_SCANCODE_MINUS;
		case '=':  return SDL_SCANCODE_EQUALS;
		case '[':  return SDL_SCANCODE_LEFTBRACKET;
		case ']':  return SDL_SCANCODE_RIGHTBRACKET;
		case '\\': return SDL_SCANCODE_BACKSLASH;
		case ';':  return SDL_SCANCODE_SEMICOLON;
		case '\'': return SDL_SCANCODE_APOSTROPHE;
		case '`':  return SDL_SCANCODE_GRAVE;
		case ',':  return SDL_SCANCODE_COMMA;
		case '.':  return SDL_SCANCODE_PERIOD;
		case '/':  return SDL_SCANCODE_SLASH;
		case '\t': return SDL_SCANCODE_TAB;
		case '\r': return SDL_SCANCODE_RETURN;
		case '\b': return SDL_SCANCODE_BACKSPACE;
		default:   return SDL_SCANCODE_UNKNOWN;
	}
}

int SDL_SetRelativeMouseMode(SDL_bool enabled)
{
	oni_relative_mouse = enabled;
	oni_mouse_rel_x = 0.0f;
	oni_mouse_rel_y = 0.0f;
	return 0;
}

void SDL_WarpMouseInWindow(SDL_Window *window, int x, int y)
{
	(void)window;
	oni_mouse_x = (float)x;
	oni_mouse_y = (float)y;
}

Uint32 SDL_GetMouseState(int *x, int *y)
{
	if (x) *x = (int)oni_mouse_x;
	if (y) *y = (int)oni_mouse_y;
	return oni_mouse_buttons;
}

/* glue for the port layer (applet focus, quit) */
void oni_sdl_set_focus(int gained)
{
	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = SDL_WINDOWEVENT;
	ev.window.event = gained ? SDL_WINDOWEVENT_FOCUS_GAINED : SDL_WINDOWEVENT_FOCUS_LOST;
	oni_ev_push(&ev);
}

void oni_sdl_request_quit(void)
{
	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = SDL_QUIT;
	oni_ev_push(&ev);
}

/* ============================================================ audio       */
/*
 * Oni mixes at 22050 Hz stereo s16 in 1024-frame callbacks. The device
 * output is 48 kHz stereo s16, submitted through the weak hooks below --
 * the port glue implements them over rt_audout. The shim's pump thread
 * calls the game's callback, resamples 22050 -> 48000 linearly, and hands
 * out 1024-frame chunks; the blocking submit paces the thread.
 */

__attribute__((weak)) int  oni_audio_out_open(void) { return -1; }
__attribute__((weak)) long oni_audio_out_rate(void) { return 48000; }
__attribute__((weak)) int  oni_audio_out_submit(const int16_t *frames, int nframes)
{
	(void)frames; (void)nframes; return -1;
}

#define ONI_AUDIO_CHUNK 1024

static SDL_AudioSpec oni_audio_spec;
static int           oni_audio_open = 0;
static volatile int  oni_audio_run = 0;
static volatile int  oni_audio_paused = 1;
static pthread_t     oni_audio_thread;

static void *oni_audio_pump(void *arg)
{
	static int16_t in_buf[ONI_AUDIO_CHUNK * 2];
	static int16_t out_buf[ONI_AUDIO_CHUNK * 2 * 4];
	static double  cursor = 0.0;
	static int     pending = 0;
	static unsigned long callbacks = 0;
	long out_rate = oni_audio_out_rate();
	(void)arg;

	while (oni_audio_run) {
		int out_count = 0;
		int j;
		int peak = 0;

		if (oni_audio_paused) {
			svcSleepThread(20 * 1000 * 1000);
			continue;
		}

		if (oni_audio_spec.callback)
			oni_audio_spec.callback(oni_audio_spec.userdata, (Uint8 *)in_buf,
			                        ONI_AUDIO_CHUNK * 2 * (int)sizeof(int16_t));
		else
			memset(in_buf, 0, sizeof(in_buf));

		for (j = 0; j < ONI_AUDIO_CHUNK * 2; j++) {
			int v = in_buf[j];
			if (v < 0) v = -v;
			if (v > peak) peak = v;
		}

		/* linear resample 22050 -> device rate; unsubmitted output frames
		   stay at the front of the next iteration's buffer */
		{
			const int n = ONI_AUDIO_CHUNK;
			const int cap = (int)(sizeof(out_buf) / sizeof(out_buf[0]) / 2);
			double ratio = 22050.0 / (double)out_rate;
			j = 0;
			while (j < n - 1 && pending + out_count < cap) {
				double idx = cursor;
				int    i0  = (int)idx;
				double fr  = idx - i0;
				int    i1  = i0 + 1;
				int    o   = pending + out_count;
				if (i1 >= n) i1 = n - 1;
				out_buf[o * 2]     = (int16_t)(in_buf[i0 * 2]     * (1.0 - fr) + in_buf[i1 * 2]     * fr);
				out_buf[o * 2 + 1] = (int16_t)(in_buf[i0 * 2 + 1] * (1.0 - fr) + in_buf[i1 * 2 + 1] * fr);
				out_count++;
				cursor += ratio;
				j = (int)cursor;
			}
			cursor -= (double)n;
			if (cursor < 0.0) cursor = 0.0;
		}

		{
			int total = pending + out_count;
			int off = 0;
			while (off + ONI_AUDIO_CHUNK <= total) {
				if (oni_audio_out_submit(out_buf + off * 2, ONI_AUDIO_CHUNK) != 0)
					break;
				off += ONI_AUDIO_CHUNK;
			}
			pending = total - off;
			if (pending && off)
				memmove(out_buf, out_buf + off * 2, pending * 2 * sizeof(int16_t));
		}

		if (callbacks % 250 == 0)
			fprintf(stderr, "[audio] callbacks=%lu peak=%d out=%d pending=%d\n",
				callbacks, peak, out_count, pending);
		callbacks++;
	}
	return NULL;
}

SDL_AudioDeviceID SDL_OpenAudioDevice(const char *device, int iscapture,
	const SDL_AudioSpec *desired, SDL_AudioSpec *obtained, int allowed_changes)
{
	(void)device; (void)iscapture; (void)allowed_changes;
	if (!desired || !desired->callback) {
		oni_sdl_set_error("audio: callback spec required");
		return 0;
	}
	if (oni_audio_out_open() != 0) {
		oni_sdl_set_error("audio: no output (oni_audio_out_open)");
		return 0;
	}
	oni_audio_spec = *desired;
	if (obtained) *obtained = *desired;
	oni_audio_open = 1;
	return 1;
}

void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause_on)
{
	if (dev != 1 || !oni_audio_open)
		return;
	if (pause_on == 0 && !oni_audio_run) {
		int rc;
		oni_audio_run = 1;
		oni_audio_paused = 0;
		rc = pthread_create(&oni_audio_thread, NULL, oni_audio_pump, NULL);
		fprintf(stderr, "[audio] pump thread %s (%d)\n", rc ? "FAILED" : "started", rc);
		if (rc) {
			oni_audio_run = 0;
			oni_audio_thread = 0;
		}
	} else if (pause_on == 0) {
		oni_audio_paused = 0;
	} else {
		oni_audio_paused = 1;
	}
}

void SDL_CloseAudioDevice(SDL_AudioDeviceID dev)
{
	if (dev != 1 || !oni_audio_open)
		return;
	oni_audio_run = 0;
	if (oni_audio_thread)
		pthread_join(oni_audio_thread, NULL);
	oni_audio_thread = 0;
	oni_audio_open = 0;
}

const char *SDL_GetCurrentAudioDriver(void) { return "audout"; }
