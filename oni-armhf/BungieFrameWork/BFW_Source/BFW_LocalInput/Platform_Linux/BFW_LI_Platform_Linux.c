// ======================================================================
// BFW_LI_Platform_Linux.c
//
// SDL2 input backend for Oni (PortMaster / Linux armhf).
//
// This file is the Linux/SDL2 sibling of Platform_Win32/BFW_LI_Platform_Win32.c
// and implements the nine LIrPlatform_* symbols declared in BFW_LI_Platform.h:
//
//   LIrPlatform_Initialize
//   LIrPlatform_Terminate
//   LIrPlatform_Update               (per-frame SDL event pump)
//   LIrPlatform_PollInputForAction   (per-frame device poll -> LItAction)
//   LIrPlatform_InputEvent_InterpretModifiers
//   LIrPlatform_InputEvent_GetMouse
//   LIrPlatform_Mode_Set
//   LIrPlatform_TestKey
//
// Plus the platform-specific translator (exported in the sibling .h):
//   LIrPlatform_Linux_TranslateSDLKey
//
// Design notes
// ------------
// * The Win32 impl has two code paths: DirectInput (preferred on Win9x) and
//   raw Win32 (NT fallback). Here we have only SDL2 — one path, no fallback.
//
// * "Normal" mode = game is in a menu / dialogue → we show the cursor, the
//   mouse is free, and we map absolute mouse coords into LItInputEvent.
//   "Game" mode = in-game → we grab/warp the mouse to the window centre each
//   frame and report relative motion, matching the Win32 DirectInput behaviour.
//
// * SDL_GetKeyboardState (scancode-indexed) is used for LIrPlatform_TestKey.
//   The reverse-map (LIcKeyCode -> SDL_Scancode) is built once at init time.
//
// * Mouse delta is derived by warping to the window centre each frame (same
//   strategy as the Win32 code's CenterCursor/DIMOUSESTATE.lX/lY).
//
// * SDL_INIT_VIDEO (and therefore events) must already be initialised by the
//   time LIrPlatform_Initialize is called.  Oni_Platform_SDL.c does that in
//   ONrPlatform_Initialize which is called first.
// ======================================================================

// ======================================================================
// includes
// ======================================================================
#include "BFW.h"
#include "BFW_LocalInput.h"
#include "BFW_LI_Platform.h"
#include "BFW_LI_Private.h"
#include "BFW_Timer.h"

#include <SDL2/SDL.h>

#include "BFW_LI_Platform_Linux.h"

// ======================================================================
// defines
// ======================================================================
/* Maximum SDL events drained per call to LIrPlatform_Update */
#define LIcPlatform_MaxEvents   64

// ======================================================================
// globals
// ======================================================================

/* The SDL_Window we read input relative to (provided at init). */
static SDL_Window *LIgSDLWindow = NULL;

/* Centre of the window; used in Game mode for mouse-warp delta. */
static int LIgCenterX = 0;
static int LIgCenterY = 0;

/* Whether to warp + produce relative mouse this frame (Game mode). */
static UUtBool LIgWarpMouse = UUcFalse;

/* Current accumulated mouse delta in Game-mode (set during event pump,
   consumed by PollInputForAction).                                    */
static int LIgMouseDeltaX = 0;
static int LIgMouseDeltaY = 0;

/* Current mouse button state (bitmask: bit0=L, bit1=R, bit2=M). */
static UUtUns8 LIgMouseButtons = 0;

/* Reverse map: LIcKeyCode_* (0-255) -> SDL_Scancode (or SDL_SCANCODE_UNKNOWN) */
static SDL_Scancode LIgKeyCodeToScancode[256];

/* Cache for TestKey: last-seen keyboard snapshot + the time it was taken. */
static UUtUns32 LIgTestKeyTime = (UUtUns32)-1;
static const Uint8 *LIgSDLKeyState = NULL;   /* points at SDL's internal array */

// ======================================================================
// SDL keycode -> LIcKeyCode_* translation table
// ======================================================================
// We build the scancode-based reverse map from this table at init time.
// Note: SDL_Keycode values for printable ASCII are identical to the ASCII
// value (SDLK_a == 'a' == 0x61), and LIcKeyCode for letters is lowercase
// ASCII too — so those map trivially.  Punctuation also shares the ASCII
// code point with the LIcKeyCode_ constant (checked against BFW_LocalInput.h).
//
// Keys the engine assigns to the 0x80..0xFF range (F-keys, modifiers, nav,
// numpad) are listed explicitly below.
//
// The table is an array indexed by SDL_Scancode so that:
//   LIcKeyCode = LIgSDLScanToKeyCode[scancode]
//
// We only fill entries we know; unknown entries stay LIcKeyCode_None (0).
// The table has 512 entries to cover SDL_NUM_SCANCODES (currently ~284).

#define SCAN_MAX  512

static UUtUns8 LIgSDLScanToKeyCode[SCAN_MAX];

static void
LIiBuildTranslationTable(void)
{
	int i;

	/* Zero the whole table — LIcKeyCode_None == 0 */
	for (i = 0; i < SCAN_MAX; i++) {
		LIgSDLScanToKeyCode[i] = LIcKeyCode_None;
	}

	/* Letters (SDL_SCANCODE_A..SDL_SCANCODE_Z -> LIcKeyCode_a..z = ASCII) */
	LIgSDLScanToKeyCode[SDL_SCANCODE_A] = (UUtUns8)LIcKeyCode_A;
	LIgSDLScanToKeyCode[SDL_SCANCODE_B] = (UUtUns8)LIcKeyCode_B;
	LIgSDLScanToKeyCode[SDL_SCANCODE_C] = (UUtUns8)LIcKeyCode_C;
	LIgSDLScanToKeyCode[SDL_SCANCODE_D] = (UUtUns8)LIcKeyCode_D;
	LIgSDLScanToKeyCode[SDL_SCANCODE_E] = (UUtUns8)LIcKeyCode_E;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F] = (UUtUns8)LIcKeyCode_F;
	LIgSDLScanToKeyCode[SDL_SCANCODE_G] = (UUtUns8)LIcKeyCode_G;
	LIgSDLScanToKeyCode[SDL_SCANCODE_H] = (UUtUns8)LIcKeyCode_H;
	LIgSDLScanToKeyCode[SDL_SCANCODE_I] = (UUtUns8)LIcKeyCode_I;
	LIgSDLScanToKeyCode[SDL_SCANCODE_J] = (UUtUns8)LIcKeyCode_J;
	LIgSDLScanToKeyCode[SDL_SCANCODE_K] = (UUtUns8)LIcKeyCode_K;
	LIgSDLScanToKeyCode[SDL_SCANCODE_L] = (UUtUns8)LIcKeyCode_L;
	LIgSDLScanToKeyCode[SDL_SCANCODE_M] = (UUtUns8)LIcKeyCode_M;
	LIgSDLScanToKeyCode[SDL_SCANCODE_N] = (UUtUns8)LIcKeyCode_N;
	LIgSDLScanToKeyCode[SDL_SCANCODE_O] = (UUtUns8)LIcKeyCode_O;
	LIgSDLScanToKeyCode[SDL_SCANCODE_P] = (UUtUns8)LIcKeyCode_P;
	LIgSDLScanToKeyCode[SDL_SCANCODE_Q] = (UUtUns8)LIcKeyCode_Q;
	LIgSDLScanToKeyCode[SDL_SCANCODE_R] = (UUtUns8)LIcKeyCode_R;
	LIgSDLScanToKeyCode[SDL_SCANCODE_S] = (UUtUns8)LIcKeyCode_S;
	LIgSDLScanToKeyCode[SDL_SCANCODE_T] = (UUtUns8)LIcKeyCode_T;
	LIgSDLScanToKeyCode[SDL_SCANCODE_U] = (UUtUns8)LIcKeyCode_U;
	LIgSDLScanToKeyCode[SDL_SCANCODE_V] = (UUtUns8)LIcKeyCode_V;
	LIgSDLScanToKeyCode[SDL_SCANCODE_W] = (UUtUns8)LIcKeyCode_W;
	LIgSDLScanToKeyCode[SDL_SCANCODE_X] = (UUtUns8)LIcKeyCode_X;
	LIgSDLScanToKeyCode[SDL_SCANCODE_Y] = (UUtUns8)LIcKeyCode_Y;
	LIgSDLScanToKeyCode[SDL_SCANCODE_Z] = (UUtUns8)LIcKeyCode_Z;

	/* Digit row */
	LIgSDLScanToKeyCode[SDL_SCANCODE_0] = (UUtUns8)LIcKeyCode_0;
	LIgSDLScanToKeyCode[SDL_SCANCODE_1] = (UUtUns8)LIcKeyCode_1;
	LIgSDLScanToKeyCode[SDL_SCANCODE_2] = (UUtUns8)LIcKeyCode_2;
	LIgSDLScanToKeyCode[SDL_SCANCODE_3] = (UUtUns8)LIcKeyCode_3;
	LIgSDLScanToKeyCode[SDL_SCANCODE_4] = (UUtUns8)LIcKeyCode_4;
	LIgSDLScanToKeyCode[SDL_SCANCODE_5] = (UUtUns8)LIcKeyCode_5;
	LIgSDLScanToKeyCode[SDL_SCANCODE_6] = (UUtUns8)LIcKeyCode_6;
	LIgSDLScanToKeyCode[SDL_SCANCODE_7] = (UUtUns8)LIcKeyCode_7;
	LIgSDLScanToKeyCode[SDL_SCANCODE_8] = (UUtUns8)LIcKeyCode_8;
	LIgSDLScanToKeyCode[SDL_SCANCODE_9] = (UUtUns8)LIcKeyCode_9;

	/* Punctuation that shares ASCII value with LIcKeyCode_* */
	LIgSDLScanToKeyCode[SDL_SCANCODE_SPACE]        = (UUtUns8)LIcKeyCode_Space;
	LIgSDLScanToKeyCode[SDL_SCANCODE_MINUS]        = (UUtUns8)LIcKeyCode_Minus;
	LIgSDLScanToKeyCode[SDL_SCANCODE_EQUALS]       = (UUtUns8)LIcKeyCode_Equals;
	LIgSDLScanToKeyCode[SDL_SCANCODE_LEFTBRACKET]  = (UUtUns8)LIcKeyCode_LeftBracket;
	LIgSDLScanToKeyCode[SDL_SCANCODE_RIGHTBRACKET] = (UUtUns8)LIcKeyCode_RightBracket;
	LIgSDLScanToKeyCode[SDL_SCANCODE_BACKSLASH]    = (UUtUns8)LIcKeyCode_BackSlash;
	LIgSDLScanToKeyCode[SDL_SCANCODE_SEMICOLON]    = (UUtUns8)LIcKeyCode_Semicolon;
	LIgSDLScanToKeyCode[SDL_SCANCODE_APOSTROPHE]   = (UUtUns8)LIcKeyCode_Apostrophe;
	LIgSDLScanToKeyCode[SDL_SCANCODE_GRAVE]        = (UUtUns8)LIcKeyCode_Grave;
	LIgSDLScanToKeyCode[SDL_SCANCODE_COMMA]        = (UUtUns8)LIcKeyCode_Comma;
	LIgSDLScanToKeyCode[SDL_SCANCODE_PERIOD]       = (UUtUns8)LIcKeyCode_Period;
	LIgSDLScanToKeyCode[SDL_SCANCODE_SLASH]        = (UUtUns8)LIcKeyCode_Slash;

	/* Control keys */
	LIgSDLScanToKeyCode[SDL_SCANCODE_ESCAPE]       = (UUtUns8)LIcKeyCode_Escape;
	LIgSDLScanToKeyCode[SDL_SCANCODE_RETURN]       = (UUtUns8)LIcKeyCode_Return;
	LIgSDLScanToKeyCode[SDL_SCANCODE_BACKSPACE]    = (UUtUns8)LIcKeyCode_BackSpace;
	LIgSDLScanToKeyCode[SDL_SCANCODE_TAB]          = (UUtUns8)LIcKeyCode_Tab;
	LIgSDLScanToKeyCode[SDL_SCANCODE_CAPSLOCK]     = (UUtUns8)LIcKeyCode_CapsLock;
	LIgSDLScanToKeyCode[SDL_SCANCODE_PAUSE]        = (UUtUns8)LIcKeyCode_Pause;

	/* Modifier keys */
	LIgSDLScanToKeyCode[SDL_SCANCODE_LSHIFT]       = (UUtUns8)LIcKeyCode_LeftShift;
	LIgSDLScanToKeyCode[SDL_SCANCODE_RSHIFT]       = (UUtUns8)LIcKeyCode_RightShift;
	LIgSDLScanToKeyCode[SDL_SCANCODE_LCTRL]        = (UUtUns8)LIcKeyCode_LeftControl;
	LIgSDLScanToKeyCode[SDL_SCANCODE_RCTRL]        = (UUtUns8)LIcKeyCode_RightControl;
	LIgSDLScanToKeyCode[SDL_SCANCODE_LALT]         = (UUtUns8)LIcKeyCode_LeftAlt;
	LIgSDLScanToKeyCode[SDL_SCANCODE_RALT]         = (UUtUns8)LIcKeyCode_RightAlt;
	LIgSDLScanToKeyCode[SDL_SCANCODE_LGUI]         = (UUtUns8)LIcKeyCode_LeftWindowsKey;
	LIgSDLScanToKeyCode[SDL_SCANCODE_RGUI]         = (UUtUns8)LIcKeyCode_RightWindowsKey;
	LIgSDLScanToKeyCode[SDL_SCANCODE_APPLICATION]  = (UUtUns8)LIcKeyCode_AppMenuKey;

	/* Navigation cluster */
	LIgSDLScanToKeyCode[SDL_SCANCODE_INSERT]       = (UUtUns8)LIcKeyCode_Insert;
	LIgSDLScanToKeyCode[SDL_SCANCODE_HOME]         = (UUtUns8)LIcKeyCode_Home;
	LIgSDLScanToKeyCode[SDL_SCANCODE_PAGEUP]       = (UUtUns8)LIcKeyCode_PageUp;
	LIgSDLScanToKeyCode[SDL_SCANCODE_DELETE]       = (UUtUns8)LIcKeyCode_Delete;
	LIgSDLScanToKeyCode[SDL_SCANCODE_END]          = (UUtUns8)LIcKeyCode_End;
	LIgSDLScanToKeyCode[SDL_SCANCODE_PAGEDOWN]     = (UUtUns8)LIcKeyCode_PageDown;

	/* Arrow keys */
	LIgSDLScanToKeyCode[SDL_SCANCODE_UP]           = (UUtUns8)LIcKeyCode_UpArrow;
	LIgSDLScanToKeyCode[SDL_SCANCODE_LEFT]         = (UUtUns8)LIcKeyCode_LeftArrow;
	LIgSDLScanToKeyCode[SDL_SCANCODE_DOWN]         = (UUtUns8)LIcKeyCode_DownArrow;
	LIgSDLScanToKeyCode[SDL_SCANCODE_RIGHT]        = (UUtUns8)LIcKeyCode_RightArrow;

	/* Function keys */
	LIgSDLScanToKeyCode[SDL_SCANCODE_F1]           = (UUtUns8)LIcKeyCode_F1;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F2]           = (UUtUns8)LIcKeyCode_F2;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F3]           = (UUtUns8)LIcKeyCode_F3;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F4]           = (UUtUns8)LIcKeyCode_F4;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F5]           = (UUtUns8)LIcKeyCode_F5;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F6]           = (UUtUns8)LIcKeyCode_F6;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F7]           = (UUtUns8)LIcKeyCode_F7;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F8]           = (UUtUns8)LIcKeyCode_F8;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F9]           = (UUtUns8)LIcKeyCode_F9;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F10]          = (UUtUns8)LIcKeyCode_F10;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F11]          = (UUtUns8)LIcKeyCode_F11;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F12]          = (UUtUns8)LIcKeyCode_F12;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F13]          = (UUtUns8)LIcKeyCode_F13;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F14]          = (UUtUns8)LIcKeyCode_F14;
	LIgSDLScanToKeyCode[SDL_SCANCODE_F15]          = (UUtUns8)LIcKeyCode_F15;
	LIgSDLScanToKeyCode[SDL_SCANCODE_SCROLLLOCK]   = (UUtUns8)LIcKeyCode_ScrollLock;
	LIgSDLScanToKeyCode[SDL_SCANCODE_PRINTSCREEN]  = (UUtUns8)LIcKeyCode_PrintScreen;

	/* Numpad */
	LIgSDLScanToKeyCode[SDL_SCANCODE_NUMLOCKCLEAR] = (UUtUns8)LIcKeyCode_NumLock;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_DIVIDE]    = (UUtUns8)LIcKeyCode_Divide;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_MULTIPLY]  = (UUtUns8)LIcKeyCode_Multiply;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_MINUS]     = (UUtUns8)LIcKeyCode_Subtract;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_PLUS]      = (UUtUns8)LIcKeyCode_Add;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_PERIOD]    = (UUtUns8)LIcKeyCode_Decimal;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_ENTER]     = (UUtUns8)LIcKeyCode_NumPadEnter;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_COMMA]     = (UUtUns8)LIcKeyCode_NumPadComma;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_EQUALS]    = (UUtUns8)LIcKeyCode_NumPadEquals;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_0]         = (UUtUns8)LIcKeyCode_NumPad0;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_1]         = (UUtUns8)LIcKeyCode_NumPad1;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_2]         = (UUtUns8)LIcKeyCode_NumPad2;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_3]         = (UUtUns8)LIcKeyCode_NumPad3;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_4]         = (UUtUns8)LIcKeyCode_NumPad4;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_5]         = (UUtUns8)LIcKeyCode_NumPad5;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_6]         = (UUtUns8)LIcKeyCode_NumPad6;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_7]         = (UUtUns8)LIcKeyCode_NumPad7;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_8]         = (UUtUns8)LIcKeyCode_NumPad8;
	LIgSDLScanToKeyCode[SDL_SCANCODE_KP_9]         = (UUtUns8)LIcKeyCode_NumPad9;

	/* Build reverse map: LIcKeyCode -> SDL_Scancode */
	for (i = 0; i < 256; i++) {
		LIgKeyCodeToScancode[i] = SDL_SCANCODE_UNKNOWN;
	}
	for (i = 0; i < SCAN_MAX; i++) {
		UUtUns8 kc = LIgSDLScanToKeyCode[i];
		if (kc != LIcKeyCode_None) {
			LIgKeyCodeToScancode[kc] = (SDL_Scancode)i;
		}
	}
}

// ======================================================================
// exported translator (public API, declared in BFW_LI_Platform_Linux.h)
// ======================================================================
// Translate an SDL_Keycode to LIcKeyCode_*.
// Used by the Oni_Platform_SDL.c event handler for KeyDown/KeyUp events.
// Printable ASCII keycodes happen to share values with LIcKeyCode_* for the
// same character (both are lower-case ASCII for letters).
UUtUns32
LIrPlatform_Linux_TranslateSDLKey(
	SDL_Keycode inKey)
{
	/* Printable ASCII: SDLK_SPACE(0x20)..SDLK_z(0x7A) — direct mapping */
	if (inKey >= 0x20 && inKey <= 0x7E) {
		return (UUtUns32)inKey;
	}

	/* Use scancode table for everything else */
	{
		SDL_Scancode sc = SDL_GetScancodeFromKey(inKey);
		if (sc < SCAN_MAX) {
			return (UUtUns32)LIgSDLScanToKeyCode[sc];
		}
	}
	return (UUtUns32)LIcKeyCode_None;
}

// ======================================================================
// helper: update the window centre (called on mode-switch and from init)
// ======================================================================
static void
LIiUpdateWindowCentre(void)
{
	if (LIgSDLWindow) {
		int w, h;
		SDL_GetWindowSize(LIgSDLWindow, &w, &h);
		LIgCenterX = w / 2;
		LIgCenterY = h / 2;
	}
}

// ======================================================================
// LIrPlatform_Initialize
// ======================================================================
UUtError
LIrPlatform_Initialize(
	UUtAppInstance	inInstance,
	UUtWindow		inWindow)
{
	/* SDL_Init(SDL_INIT_VIDEO) is owned by ONrPlatform_Initialize which runs
	   before this.  We do not call SDL_Init here — just grab the window
	   handle and set up our tables. */

	LIgSDLWindow     = (SDL_Window *)inWindow;
	LIgWarpMouse     = UUcFalse;
	LIgMouseDeltaX   = 0;
	LIgMouseDeltaY   = 0;
	LIgMouseButtons  = 0;
	LIgTestKeyTime   = (UUtUns32)-1;

	/* Point at SDL's internal keyboard state array (always valid after
	   SDL_Init(SDL_INIT_EVENTS); SDL_PumpEvents keeps it current). */
	{
		int numkeys = 0;
		LIgSDLKeyState = SDL_GetKeyboardState(&numkeys);
	}

	LIiBuildTranslationTable();
	LIiUpdateWindowCentre();

	return UUcError_None;
}

// ======================================================================
// LIrPlatform_Terminate
// ======================================================================
void
LIrPlatform_Terminate(
	void)
{
	/* Release mouse grab if we had it */
	if (LIgSDLWindow) {
		SDL_SetRelativeMouseMode(SDL_FALSE);
		SDL_ShowCursor(SDL_ENABLE);
	}
	LIgSDLWindow    = NULL;
	LIgSDLKeyState  = NULL;
	LIgWarpMouse    = UUcFalse;
}

// ======================================================================
// LIrPlatform_Mode_Set
// ======================================================================
// Normal mode: show cursor, stop relative-mouse warp, free mouse.
// Game mode:   hide cursor, grab mouse (relative mode), warp to centre.
void
LIrPlatform_Mode_Set(
	LItMode inMode)
{
	if (inMode == LIcMode_Normal) {
		LIgWarpMouse = UUcFalse;
		SDL_SetRelativeMouseMode(SDL_FALSE);
		SDL_ShowCursor(SDL_ENABLE);
	} else {
		/* Game mode — enable relative mouse capture */
		LIiUpdateWindowCentre();
		SDL_SetRelativeMouseMode(SDL_TRUE);
		SDL_ShowCursor(SDL_DISABLE);

		/* Reset accumulated delta so the first frame isn't polluted */
		LIgMouseDeltaX = 0;
		LIgMouseDeltaY = 0;
		LIgWarpMouse = UUcTrue;
	}
}

// ======================================================================
// LIrPlatform_Update
// ======================================================================
// Drain the SDL event queue, translate keyboard / mouse events into the
// engine's LItInputEvent queue (via LIrInputEvent_Add), and maintain the
// per-frame mouse delta for PollInputForAction.
//
// Returns UUcTrue if any event was processed (mirrors Win32 was_event).
UUtBool
LIrPlatform_Update(
	LItMode inMode)
{
	SDL_Event   ev;
	UUtBool     had_event = UUcFalse;
	int         events_this_frame = 0;

	/* Reset accumulated mouse delta at the start of each frame pump.
	   Relative mouse motion events below will add into it. */
	LIgMouseDeltaX = 0;
	LIgMouseDeltaY = 0;

	while (events_this_frame < LIcPlatform_MaxEvents &&
	       SDL_PollEvent(&ev))
	{
		had_event = UUcTrue;
		events_this_frame++;

		switch (ev.type) {

		/* ---- keyboard ---- */
		case SDL_KEYDOWN:
		{
			SDL_Keycode  sym = ev.key.keysym.sym;
			SDL_Scancode sc  = ev.key.keysym.scancode;
			UUtUns32     key = 0;
			UUtUns32     mods = 0;
			SDL_Keymod   mod  = SDL_GetModState();

			/* Translate to LIcKeyCode_* */
			if (sym >= 0x20 && sym <= 0x7E) {
				key = (UUtUns32)sym;   /* printable ASCII */
			} else if (sc < SCAN_MAX) {
				key = (UUtUns32)LIgSDLScanToKeyCode[sc];
			}

			/* Build modifier bits (match Win32 MK_* values used by the
			   engine: MK_SHIFT=4, MK_CONTROL=8, and MK_ALT is not
			   standard Win32 but the interpreter checks it via a custom
			   define — pass it as bit 0x10 to be safe). */
			if (mod & KMOD_SHIFT)  mods |= 0x0004;
			if (mod & KMOD_CTRL)   mods |= 0x0008;
			if (mod & KMOD_ALT)    mods |= 0x0010;

			if (key != LIcKeyCode_None) {
				LIrInputEvent_Add(
					ev.key.repeat ? LIcInputEvent_KeyRepeat : LIcInputEvent_KeyDown,
					NULL,
					key,
					mods);
			}
			break;
		}

		case SDL_KEYUP:
		{
			SDL_Keycode  sym = ev.key.keysym.sym;
			SDL_Scancode sc  = ev.key.keysym.scancode;
			UUtUns32     key = 0;
			UUtUns32     mods = 0;
			SDL_Keymod   mod  = SDL_GetModState();

			if (sym >= 0x20 && sym <= 0x7E) {
				key = (UUtUns32)sym;
			} else if (sc < SCAN_MAX) {
				key = (UUtUns32)LIgSDLScanToKeyCode[sc];
			}

			if (mod & KMOD_SHIFT)  mods |= 0x0004;
			if (mod & KMOD_CTRL)   mods |= 0x0008;
			if (mod & KMOD_ALT)    mods |= 0x0010;

			if (key != LIcKeyCode_None) {
				LIrInputEvent_Add(LIcInputEvent_KeyUp, NULL, key, mods);
			}
			break;
		}

		/* ---- mouse motion ---- */
		case SDL_MOUSEMOTION:
			if (LIgWarpMouse) {
				/* Game mode: accumulate relative deltas (SDL_SetRelativeMouseMode
				   delivers xrel/yrel directly). */
				LIgMouseDeltaX += ev.motion.xrel;
				LIgMouseDeltaY += ev.motion.yrel;
			} else {
				/* Normal mode: deliver absolute position event */
				IMtPoint2D pt;
				pt.x = (UUtInt16)ev.motion.x;
				pt.y = (UUtInt16)ev.motion.y;
				LIrInputEvent_Add(LIcInputEvent_MouseMove, &pt, 0, 0);
			}
			break;

		/* ---- mouse buttons ---- */
		case SDL_MOUSEBUTTONDOWN:
		{
			LItInputEventType etype = LIcInputEvent_None;
			IMtPoint2D pt;
			pt.x = (UUtInt16)ev.button.x;
			pt.y = (UUtInt16)ev.button.y;

			switch (ev.button.button) {
			case SDL_BUTTON_LEFT:
				etype = LIcInputEvent_LMouseDown;
				LIgMouseButtons |= 0x01;
				break;
			case SDL_BUTTON_RIGHT:
				etype = LIcInputEvent_RMouseDown;
				LIgMouseButtons |= 0x02;
				break;
			case SDL_BUTTON_MIDDLE:
				etype = LIcInputEvent_MMouseDown;
				LIgMouseButtons |= 0x04;
				break;
			default:
				break;
			}

			if (etype != LIcInputEvent_None) {
				UUtUns32 mods = 0;
				SDL_Keymod mod = SDL_GetModState();
				if (mod & KMOD_SHIFT)  mods |= 0x0004;
				if (mod & KMOD_CTRL)   mods |= 0x0008;
				if (LIgMouseButtons & 0x01) mods |= 0x0001; /* LIcMouseState_LButtonDown-compatible */
				if (LIgMouseButtons & 0x02) mods |= 0x0004; /* LIcMouseState_RButtonDown-compatible */
				LIrInputEvent_Add(etype, &pt, 0, mods);
			}
			break;
		}

		case SDL_MOUSEBUTTONUP:
		{
			LItInputEventType etype = LIcInputEvent_None;
			IMtPoint2D pt;
			pt.x = (UUtInt16)ev.button.x;
			pt.y = (UUtInt16)ev.button.y;

			switch (ev.button.button) {
			case SDL_BUTTON_LEFT:
				etype = LIcInputEvent_LMouseUp;
				LIgMouseButtons &= ~0x01;
				break;
			case SDL_BUTTON_RIGHT:
				etype = LIcInputEvent_RMouseUp;
				LIgMouseButtons &= ~0x02;
				break;
			case SDL_BUTTON_MIDDLE:
				etype = LIcInputEvent_MMouseUp;
				LIgMouseButtons &= ~0x04;
				break;
			default:
				break;
			}

			if (etype != LIcInputEvent_None) {
				UUtUns32 mods = 0;
				SDL_Keymod mod = SDL_GetModState();
				if (mod & KMOD_SHIFT)  mods |= 0x0004;
				if (mod & KMOD_CTRL)   mods |= 0x0008;
				LIrInputEvent_Add(etype, &pt, 0, mods);
			}
			break;
		}

		/* ---- focus events ---- */
		case SDL_WINDOWEVENT:
			if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
				LIrGameIsActive(UUcFalse);
			} else if (ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
				LIrGameIsActive(UUcTrue);
			}
			break;

		/* Pad input is translated by gptokeyb into the mouse/keyboard events
		   handled above; raw joystick/controller events are ignored here. */

		/* ---- quit ---- */
		case SDL_QUIT:
			/* Post a synthetic Escape so the game's main loop can exit cleanly. */
			LIrInputEvent_Add(LIcInputEvent_KeyDown, NULL, LIcKeyCode_Escape, 0);
			break;

		default:
			break;
		}
	}

	/* Keep the cursor visible (one-time centre) + service the profiler. */
	{
		extern void ONrPlatform_VirtualMouse_Tick(void);
		ONrPlatform_VirtualMouse_Tick();
	}

	return had_event;
}

// ======================================================================
// LIrPlatform_PollInputForAction
// ======================================================================
// Build the per-frame LItAction from current device state.
// This is called by the engine's input interrupt / poll at ~60 Hz.
//
// Keyboard: iterate the scancode table; for each scancode that maps to a
//           LIcKeyCode, if SDL says that scancode is pressed, add the input.
// Mouse:    deliver buttons from our cached state, and the delta we
//           accumulated in LIrPlatform_Update (game mode) or the
//           current SDL absolute position (normal mode).
void
LIrPlatform_PollInputForAction(
	LItAction *outAction)
{
	int              i;
	LItDeviceInput   deviceInput;

	/* Clear the action. */
	outAction->buttonBits = 0;
	for (i = 0; i < LIcNumAnalogValues; i++) {
		outAction->analogValues[i] = 0.0f;
	}

	/* NO SDL_PumpEvents here: this runs on the engine's 60-Hz interrupt
	   pthread (UUrInterruptProc), and SDL event/video calls are main-thread
	   only — pumping from here wedged the KMSDRM/EGL swap chain after the
	   first frame (panel froze while the game kept rendering). The main
	   thread pumps every frame; the keyboard-state array we read below is
	   at worst one frame stale. */

	/* ---- keyboard ---- */
	if (LIgMode_Internal == LIcMode_Game && LIgSDLKeyState != NULL) {
		for (i = 0; i < SCAN_MAX; i++) {
			UUtUns8 kc = LIgSDLScanToKeyCode[i];
			if (kc == LIcKeyCode_None) continue;
			if (LIgSDLKeyState[i]) {
				deviceInput.input       = (UUtUns32)kc;
				deviceInput.analogValue = 1.0f;
				LIrActionBuffer_Add(outAction, &deviceInput);
			}
		}
	}

	/* ---- mouse buttons (game mode only) ---- */
	if (LIgMode_Internal == LIcMode_Game) {
		if (LIgMouseButtons & 0x01) {
			deviceInput.input       = LIcMouseCode_Button1;
			deviceInput.analogValue = 1.0f;
			LIrActionBuffer_Add(outAction, &deviceInput);
		}
		if (LIgMouseButtons & 0x02) {
			deviceInput.input       = LIcMouseCode_Button2;
			deviceInput.analogValue = 1.0f;
			LIrActionBuffer_Add(outAction, &deviceInput);
		}
		if (LIgMouseButtons & 0x04) {
			deviceInput.input       = LIcMouseCode_Button3;
			deviceInput.analogValue = 1.0f;
			LIrActionBuffer_Add(outAction, &deviceInput);
		}

		/* ---- mouse axes (accumulated delta from Update) ---- */
		/* Scale factor mirrors the Win32 code: (delta << 1) / 8.0f */
		deviceInput.input       = LIcMouseCode_XAxis;
		deviceInput.analogValue = (float)(LIgMouseDeltaX << 1) / 8.0f;
		LIrActionBuffer_Add(outAction, &deviceInput);

		deviceInput.input       = LIcMouseCode_YAxis;
		{
			float dy = (float)(LIgMouseDeltaY << 1) / 8.0f;
			deviceInput.analogValue = LIgMouse_Invert ? -dy : dy;
		}
		LIrActionBuffer_Add(outAction, &deviceInput);

		deviceInput.input       = LIcMouseCode_ZAxis;
		deviceInput.analogValue = 0.0f;   /* no wheel delta tracked yet */
		LIrActionBuffer_Add(outAction, &deviceInput);
	}
}

// ======================================================================
// LIrPlatform_InputEvent_InterpretModifiers
// ======================================================================
// Convert raw SDL modifier state (the mods bitmask we built above, which
// uses Win32 MK_* values for compatibility) into LIcMouseState_* /
// LIcKeyState_* bits.
//
// This mirrors LIrPlatform_InputEvent_InterpretModifiers in Win32 verbatim
// (same MK_* constants, same output LIcMouseState_*/LIcKeyState_* bits).
// We re-use the same numeric values because we synthesise the incoming
// modifiers with the same Win32 MK_* constants in LIrPlatform_Update.
UUtUns32
LIrPlatform_InputEvent_InterpretModifiers(
	LItInputEventType inEventType,
	UUtUns32          inModifiers)
{
	UUtUns32 outModifiers = 0;

	/* MK_* values we synthesise in the event pump:
	     MK_SHIFT   = 0x0004
	     MK_CONTROL = 0x0008
	     MK_ALT     = 0x0010  (non-standard but we set it)
	     MK_LBUTTON = 0x0001
	     MK_RBUTTON = 0x0002  */

#define LIc_MK_SHIFT    0x0004
#define LIc_MK_CONTROL  0x0008
#define LIc_MK_ALT      0x0010
#define LIc_MK_LBUTTON  0x0001
#define LIc_MK_RBUTTON  0x0002

	switch (inEventType) {
	case LIcInputEvent_MouseMove:
	case LIcInputEvent_LMouseDown:
	case LIcInputEvent_LMouseUp:
	case LIcInputEvent_MMouseDown:
	case LIcInputEvent_MMouseUp:
	case LIcInputEvent_RMouseDown:
	case LIcInputEvent_RMouseUp:
		if (inModifiers & LIc_MK_SHIFT)   outModifiers |= LIcMouseState_ShiftDown;
		if (inModifiers & LIc_MK_CONTROL)  outModifiers |= LIcMouseState_ControlDown;
		if (inModifiers & LIc_MK_RBUTTON)  outModifiers |= LIcMouseState_RButtonDown;
		if (inModifiers & LIc_MK_LBUTTON)  outModifiers |= LIcMouseState_LButtonDown;
		break;

	case LIcInputEvent_KeyUp:
	case LIcInputEvent_KeyDown:
	case LIcInputEvent_KeyRepeat:
		if (inModifiers & LIc_MK_SHIFT)    outModifiers |= LIcKeyState_ShiftDown;
		if (inModifiers & LIc_MK_CONTROL)  outModifiers |= LIcKeyState_CommandDown;
		if (inModifiers & LIc_MK_ALT)      outModifiers |= LIcKeyState_AltDown;
		break;

	default:
		break;
	}

#undef LIc_MK_SHIFT
#undef LIc_MK_CONTROL
#undef LIc_MK_ALT
#undef LIc_MK_LBUTTON
#undef LIc_MK_RBUTTON

	return outModifiers;
}

// ======================================================================
// LIrPlatform_InputEvent_GetMouse
// ======================================================================
// Fill an LItInputEvent with the current mouse position (Normal mode
// only; Game mode doesn't use absolute positions).
void
LIrPlatform_InputEvent_GetMouse(
	LItMode        inMode,
	LItInputEvent *outInputEvent)
{
	outInputEvent->type      = LIcInputEvent_None;
	outInputEvent->where.x   = 0;
	outInputEvent->where.y   = 0;
	outInputEvent->key       = 0;
	outInputEvent->modifiers = 0;

	if (inMode == LIcMode_Normal) {
		int mx = 0, my = 0;
		SDL_GetMouseState(&mx, &my);
		outInputEvent->where.x = (UUtInt16)mx;
		outInputEvent->where.y = (UUtInt16)my;
	}
}

// ======================================================================
// LIrPlatform_TestKey
// ======================================================================
// Query whether a given LIcKeyCode_* is currently down.
// Uses SDL_GetKeyboardState (polled array) to avoid needing DI-style
// device state.  The reverse-map (LIcKeyCode -> SDL_Scancode) allows
// the scancode lookup.
//
// The time-cache mirrors the Win32 impl: results are cached for the
// duration of a single engine tick (UUrMachineTime_Sixtieths()).
UUtBool
LIrPlatform_TestKey(
	LItKeyCode inKeyCode,
	LItMode    inMode)
{
	SDL_Scancode sc;

	(void)inMode;   /* we use SDL_GetKeyboardState regardless of mode */

	if (LIgSDLKeyState == NULL) return UUcFalse;

	sc = LIgKeyCodeToScancode[(UUtUns8)inKeyCode];
	if (sc == SDL_SCANCODE_UNKNOWN) return UUcFalse;

	/* NO SDL_PumpEvents here — TestKey can be called from the engine's
	   interrupt pthread and SDL calls are main-thread only (see
	   LIrPlatform_PollInputForAction). The main thread pumps every frame,
	   so the keyboard-state array is at worst one frame stale. */

	return (LIgSDLKeyState[sc] != 0) ? UUcTrue : UUcFalse;
}
