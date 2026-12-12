/*
 * SDL2/SDL.h -- a minimal self-contained SDL2 API subset for the Nintendo
 * Switch port of Oni (android32/libnx32 + mesa32 stack).
 *
 * This is NOT the real SDL2. It declares just the subset of the SDL2 API
 * that Oni's Platform_Linux files use, with the shim implementation living
 * in sdl_switch.c. Because the shim is both the producer and the consumer
 * of every value here, enum values only need internal consistency (the one
 * exception: SDL_Keycode for printable ASCII is the ASCII value, which the
 * engine relies on, same as real SDL).
 *
 * Covered:
 *   types, SDL_Event (keyboard/mouse/window/quit), scancodes + keycodes +
 *   keymods, mouse buttons, init flags, window flags, GL attributes,
 *   SDL_AudioSpec + AUDIO_S16LSB, SDL_DisplayMode, and the ~35 functions
 *   the platform layer calls.
 */
#ifndef ONI_SWITCH_MINI_SDL_H
#define ONI_SWITCH_MINI_SDL_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ types */
typedef uint8_t  Uint8;
typedef int8_t   Sint8;
typedef uint16_t Uint16;
typedef int16_t  Sint16;
typedef uint32_t Uint32;
typedef int32_t  Sint32;
typedef uint64_t Uint64;
typedef int64_t  Sint64;
typedef int      SDL_bool;
#define SDL_TRUE  1
#define SDL_FALSE 0

#define SDL_ENABLE  1
#define SDL_DISABLE 0

/* ------------------------------------------------------------- scancodes */
/* Own numbering, dense from 1; SDL_NUM_SCANCODES kept <= 512 because Oni's
 * LI backend indexes its tables by scancode. */
typedef enum {
	SDL_SCANCODE_UNKNOWN = 0,
	SDL_SCANCODE_A, SDL_SCANCODE_B, SDL_SCANCODE_C, SDL_SCANCODE_D,
	SDL_SCANCODE_E, SDL_SCANCODE_F, SDL_SCANCODE_G, SDL_SCANCODE_H,
	SDL_SCANCODE_I, SDL_SCANCODE_J, SDL_SCANCODE_K, SDL_SCANCODE_L,
	SDL_SCANCODE_M, SDL_SCANCODE_N, SDL_SCANCODE_O, SDL_SCANCODE_P,
	SDL_SCANCODE_Q, SDL_SCANCODE_R, SDL_SCANCODE_S, SDL_SCANCODE_T,
	SDL_SCANCODE_U, SDL_SCANCODE_V, SDL_SCANCODE_W, SDL_SCANCODE_X,
	SDL_SCANCODE_Y, SDL_SCANCODE_Z,
	SDL_SCANCODE_0, SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3,
	SDL_SCANCODE_4, SDL_SCANCODE_5, SDL_SCANCODE_6, SDL_SCANCODE_7,
	SDL_SCANCODE_8, SDL_SCANCODE_9,
	SDL_SCANCODE_SPACE, SDL_SCANCODE_MINUS, SDL_SCANCODE_EQUALS,
	SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_RIGHTBRACKET, SDL_SCANCODE_BACKSLASH,
	SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_APOSTROPHE, SDL_SCANCODE_GRAVE,
	SDL_SCANCODE_COMMA, SDL_SCANCODE_PERIOD, SDL_SCANCODE_SLASH,
	SDL_SCANCODE_ESCAPE, SDL_SCANCODE_RETURN, SDL_SCANCODE_BACKSPACE,
	SDL_SCANCODE_TAB, SDL_SCANCODE_CAPSLOCK, SDL_SCANCODE_PAUSE,
	SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT,
	SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL,
	SDL_SCANCODE_LALT, SDL_SCANCODE_RALT,
	SDL_SCANCODE_LGUI, SDL_SCANCODE_RGUI,
	SDL_SCANCODE_APPLICATION,
	SDL_SCANCODE_INSERT, SDL_SCANCODE_HOME, SDL_SCANCODE_PAGEUP,
	SDL_SCANCODE_DELETE, SDL_SCANCODE_END, SDL_SCANCODE_PAGEDOWN,
	SDL_SCANCODE_UP, SDL_SCANCODE_LEFT, SDL_SCANCODE_DOWN, SDL_SCANCODE_RIGHT,
	SDL_SCANCODE_F1, SDL_SCANCODE_F2, SDL_SCANCODE_F3, SDL_SCANCODE_F4,
	SDL_SCANCODE_F5, SDL_SCANCODE_F6, SDL_SCANCODE_F7, SDL_SCANCODE_F8,
	SDL_SCANCODE_F9, SDL_SCANCODE_F10, SDL_SCANCODE_F11, SDL_SCANCODE_F12,
	SDL_SCANCODE_F13, SDL_SCANCODE_F14, SDL_SCANCODE_F15,
	SDL_SCANCODE_SCROLLLOCK, SDL_SCANCODE_PRINTSCREEN,
	SDL_SCANCODE_NUMLOCKCLEAR,
	SDL_SCANCODE_KP_DIVIDE, SDL_SCANCODE_KP_MULTIPLY, SDL_SCANCODE_KP_MINUS,
	SDL_SCANCODE_KP_PLUS, SDL_SCANCODE_KP_PERIOD, SDL_SCANCODE_KP_ENTER,
	SDL_SCANCODE_KP_COMMA, SDL_SCANCODE_KP_EQUALS,
	SDL_SCANCODE_KP_0, SDL_SCANCODE_KP_1, SDL_SCANCODE_KP_2, SDL_SCANCODE_KP_3,
	SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_5, SDL_SCANCODE_KP_6, SDL_SCANCODE_KP_7,
	SDL_SCANCODE_KP_8, SDL_SCANCODE_KP_9,
	ONI_SDL_NUM_SCANCODES
} SDL_Scancode;
#define SDL_NUM_SCANCODES ONI_SDL_NUM_SCANCODES

/* --------------------------------------------------------------- keycodes */
typedef Sint32 SDL_Keycode;
/* Printable ASCII keycodes are the ASCII value (real SDL does the same;
 * Oni's key translation depends on it). Non-printables live above 0x40000000,
 * mirroring SDL's scancode|mask scheme so values never collide with ASCII. */
#define ONI_SDLK_SCANCODE_MASK (1 << 30)
#define ONI_SDLK_FROM_SCANCODE(sc) ((SDL_Keycode)((sc) | ONI_SDLK_SCANCODE_MASK))

#define SDLK_ESCAPE     ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_ESCAPE)
#define SDLK_RETURN     ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_RETURN)
#define SDLK_KP_ENTER   ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_KP_ENTER)
#define SDLK_BACKSPACE  ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_BACKSPACE)
#define SDLK_TAB        ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_TAB)
#define SDLK_SPACE      0x20
#define SDLK_F1         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F1)
#define SDLK_F2         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F2)
#define SDLK_F3         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F3)
#define SDLK_F4         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F4)
#define SDLK_F5         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F5)
#define SDLK_F6         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F6)
#define SDLK_F7         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F7)
#define SDLK_F8         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F8)
#define SDLK_F9         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F9)
#define SDLK_F10        ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F10)
#define SDLK_F11        ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F11)
#define SDLK_F12        ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_F12)
#define SDLK_CAPSLOCK   ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_CAPSLOCK)
#define SDLK_LSHIFT     ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_LSHIFT)
#define SDLK_RSHIFT     ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_RSHIFT)
#define SDLK_LCTRL      ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_LCTRL)
#define SDLK_RCTRL      ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_RCTRL)
#define SDLK_LALT       ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_LALT)
#define SDLK_RALT       ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_RALT)
#define SDLK_LGUI       ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_LGUI)
#define SDLK_RGUI       ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_RGUI)
#define SDLK_INSERT     ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_INSERT)
#define SDLK_HOME       ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_HOME)
#define SDLK_PAGEUP     ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_PAGEUP)
#define SDLK_DELETE     ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_DELETE)
#define SDLK_END        ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_END)
#define SDLK_PAGEDOWN   ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_PAGEDOWN)
#define SDLK_UP         ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_UP)
#define SDLK_LEFT       ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_LEFT)
#define SDLK_DOWN       ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_DOWN)
#define SDLK_RIGHT      ONI_SDLK_FROM_SCANCODE(SDL_SCANCODE_RIGHT)

/* ---------------------------------------------------------------- keymods */
typedef enum {
	KMOD_NONE   = 0x0000,
	KMOD_LSHIFT = 0x0001,
	KMOD_RSHIFT = 0x0002,
	KMOD_LCTRL  = 0x0040,
	KMOD_RCTRL  = 0x0080,
	KMOD_LALT   = 0x0100,
	KMOD_RALT   = 0x0200,
	KMOD_SHIFT  = KMOD_LSHIFT | KMOD_RSHIFT,
	KMOD_CTRL   = KMOD_LCTRL | KMOD_RCTRL,
	KMOD_ALT    = KMOD_LALT | KMOD_RALT
} SDL_Keymod;

/* ------------------------------------------------------------ mouse stuff */
#define SDL_BUTTON_LEFT   1
#define SDL_BUTTON_MIDDLE 2
#define SDL_BUTTON_RIGHT  3
#define SDL_BUTTON(X)     (1 << ((X) - 1))

/* ----------------------------------------------------------------- events */
typedef enum {
	SDL_QUIT = 0x100,
	SDL_WINDOWEVENT = 0x200,
	SDL_KEYDOWN = 0x300,
	SDL_KEYUP,
	SDL_MOUSEMOTION = 0x400,
	SDL_MOUSEBUTTONDOWN,
	SDL_MOUSEBUTTONUP
} OniSdlEventType;

enum {
	SDL_WINDOWEVENT_FOCUS_GAINED = 12,
	SDL_WINDOWEVENT_FOCUS_LOST   = 13
};

typedef struct {
	Uint32 type;
	struct {
		SDL_Scancode scancode;
		SDL_Keycode  sym;
		Uint16       mod;
	} keysym;
	Uint8  repeat;
} SDL_KeyboardEvent;

typedef struct {
	Uint32 type;
	Sint32 x, y;
	Sint32 xrel, yrel;
} SDL_MouseMotionEvent;

typedef struct {
	Uint32 type;
	Uint8  button;
	Sint32 x, y;
} SDL_MouseButtonEvent;

typedef struct {
	Uint32 type;
	Uint8  event;
} SDL_WindowEvent;

typedef union SDL_Event {
	Uint32              type;
	SDL_KeyboardEvent   key;
	SDL_MouseMotionEvent motion;
	SDL_MouseButtonEvent button;
	SDL_WindowEvent     window;
} SDL_Event;

/* ------------------------------------------------------------------- init */
#define SDL_INIT_VIDEO          0x00000020u
#define SDL_INIT_AUDIO          0x00000010u
#define SDL_INIT_EVENTS         0x00004000u
#define SDL_INIT_GAMECONTROLLER 0x00002000u

int         SDL_Init(Uint32 flags);
int         SDL_InitSubSystem(Uint32 flags);
Uint32      SDL_WasInit(Uint32 flags);
void        SDL_Quit(void);
const char *SDL_GetError(void);

/* ----------------------------------------------------------------- window */
typedef struct SDL_Window SDL_Window;
#define SDL_WINDOWPOS_CENTERED 0x2FFF0000
#define SDL_WINDOW_OPENGL             0x00000002u
#define SDL_WINDOW_FULLSCREEN         0x00000001u
#define SDL_WINDOW_FULLSCREEN_DESKTOP 0x00001001u

#define SDL_PIXELFORMAT_RGB565 0x15151002u
#define SDL_PIXELFORMAT_RGB888 0x16161804u
#define SDL_BITSPERPIXEL(X) (((X) == SDL_PIXELFORMAT_RGB565) ? 16 : 32)

typedef struct {
	Uint32 format;
	int    w, h;
	int    refresh_rate;
	void  *driverdata;
} SDL_DisplayMode;

SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, Uint32 flags);
void        SDL_DestroyWindow(SDL_Window *window);
void        SDL_GetWindowSize(SDL_Window *window, int *w, int *h);
void        SDL_SetWindowSize(SDL_Window *window, int w, int h);
int         SDL_GetDesktopDisplayMode(int displayIndex, SDL_DisplayMode *mode);
int         SDL_GetNumDisplayModes(int displayIndex);
int         SDL_GetDisplayMode(int displayIndex, int modeIndex, SDL_DisplayMode *mode);
const char *SDL_GetCurrentVideoDriver(void);
int         SDL_ShowCursor(int toggle);
int         SDL_SetRelativeMouseMode(SDL_bool enabled);
void        SDL_WarpMouseInWindow(SDL_Window *window, int x, int y);
Uint32      SDL_GetMouseState(int *x, int *y);

/* --------------------------------------------------------------------- GL */
typedef void *SDL_GLContext;
typedef enum {
	SDL_GL_RED_SIZE,
	SDL_GL_GREEN_SIZE,
	SDL_GL_BLUE_SIZE,
	SDL_GL_DEPTH_SIZE,
	SDL_GL_DOUBLEBUFFER,
	SDL_GL_CONTEXT_MAJOR_VERSION,
	SDL_GL_CONTEXT_MINOR_VERSION,
	SDL_GL_CONTEXT_PROFILE_MASK
} SDL_GLattr;
#define SDL_GL_CONTEXT_PROFILE_ES             0x0004
#define SDL_GL_CONTEXT_PROFILE_COMPATIBILITY  0x0002

int            SDL_GL_SetAttribute(SDL_GLattr attr, int value);
SDL_GLContext  SDL_GL_CreateContext(SDL_Window *window);
int            SDL_GL_MakeCurrent(SDL_Window *window, SDL_GLContext context);
void           SDL_GL_SwapWindow(SDL_Window *window);
int            SDL_GL_SetSwapInterval(int interval);
void           SDL_GL_DeleteContext(SDL_GLContext context);
void          *SDL_GL_GetProcAddress(const char *proc);
int            SDL_SetWindowGammaRamp(SDL_Window *window, const Uint16 *r, const Uint16 *g, const Uint16 *b);
int            SDL_GetWindowGammaRamp(SDL_Window *window, Uint16 *r, Uint16 *g, Uint16 *b);

/* ------------------------------------------------------------------ audio */
typedef Uint16 SDL_AudioFormat;
#define AUDIO_S16LSB 0x8010
typedef Uint32 SDL_AudioDeviceID;
typedef void (*SDL_AudioCallback)(void *userdata, Uint8 *stream, int len);
typedef struct SDL_AudioSpec {
	int               freq;
	SDL_AudioFormat   format;
	Uint8             channels;
	Uint8             silence;
	Uint16            samples;
	Uint32            size;
	SDL_AudioCallback callback;
	void             *userdata;
} SDL_AudioSpec;

SDL_AudioDeviceID SDL_OpenAudioDevice(const char *device, int iscapture,
	const SDL_AudioSpec *desired, SDL_AudioSpec *obtained, int allowed_changes);
void        SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause_on);
void        SDL_CloseAudioDevice(SDL_AudioDeviceID dev);
const char *SDL_GetCurrentAudioDriver(void);

/* ----------------------------------------------------------------- events */
int  SDL_PollEvent(SDL_Event *event);
void SDL_PumpEvents(void);

/* ------------------------------------------------------------------- keys */
const Uint8   *SDL_GetKeyboardState(int *numkeys);
SDL_Keymod     SDL_GetModState(void);
SDL_Scancode   SDL_GetScancodeFromKey(SDL_Keycode key);

#ifdef __cplusplus
}
#endif
#endif /* ONI_SWITCH_MINI_SDL_H */
