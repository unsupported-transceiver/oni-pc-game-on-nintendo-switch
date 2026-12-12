/*
	FILE:	Oni_Platform_SDL.c

	PURPOSE: Linux / SDL2 platform layer for Oni. This is the Linux sibling of
	         Platform_Win32/Oni_Platform_Win32.c. It provides:
	           - SDL2 window + GL context bring-up (ONrPlatform_Initialize)
	           - an SDL event -> LIrInputEvent_Add translator (ONrPlatform_Update)
	           - the ONrPlatform_* functions the game expects (see Oni_Platform.h)
	           - a VK/SDL-key -> LIcKeyCode_* translator (currently a stub that
	             covers the common keys; flesh out as input bring-up proceeds)

	NOTE ON main(): unlike Win32 (which had WinMain), the C entry point main() is
	defined in Oni.c and is used directly on Linux. We deliberately do NOT define
	main() here. If SDL's main-shim (#define main SDL_main) is ever needed it
	should be enabled in Oni.c, not here.

	Copyright (c) 2026 Cronocide. MIT License — see COPYRIGHT at the repo root.
	(Original port file; contains no Bungie-authored code.)
*/

// ======================================================================
// includes
// ======================================================================
#include "BFW.h"

#ifndef _GNU_SOURCE
#define _GNU_SOURCE			/* for dladdr() */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

#ifndef ONI_SWITCH
#include <execinfo.h>
#include <ucontext.h>
#include <dlfcn.h>
#endif

#include <SDL2/SDL.h>

#include "BFW_Motoko.h"
#include "BFW_LocalInput.h"
#include "BFW_AppUtilities.h"

#include "Oni.h"
#include "Oni_Platform.h"

#include "BFW_Console.h"

// ======================================================================
// crash handler (port bring-up) — dumps a backtrace on fatal signals so device
// crashes are diagnosable without gdb. Needs -rdynamic for symbol names; use
// addr2line on the +offsets for exact lines. Installed via a constructor so it
// is active before main(). Output is unbuffered so progress prints survive a crash.
// On the Switch (ONI_SWITCH) the android32 runtime's own crash handler owns
// fatal signals; this whole section compiles out (no execinfo/dlfcn there).
// ======================================================================
#ifndef ONI_SWITCH
static void ONiCrash_ReportAddr(const char *label, void *addr)
{
	// Resolve an address with dladdr (works even when backtrace() can't unwind on
	// ARM). Prints the module-relative offset — feed it to:
	//   arm-linux-gnueabihf-addr2line -f -e build/oni <module_off>
	Dl_info	info;
	char	buf[320];
	int		len;

	if (dladdr(addr, &info) && info.dli_fname != NULL) {
		unsigned long fbase   = (unsigned long)info.dli_fbase;
		unsigned long modoff  = (unsigned long)addr - fbase;
		unsigned long symoff  = info.dli_saddr ? ((unsigned long)addr - (unsigned long)info.dli_saddr) : 0UL;
		len = snprintf(buf, sizeof(buf), "  %s = %p  %s(%s+0x%lx)  module_off=0x%lx\n",
			label, addr, info.dli_fname,
			info.dli_sname ? info.dli_sname : "?", symoff, modoff);
	} else {
		len = snprintf(buf, sizeof(buf), "  %s = %p  (unresolved)\n", label, addr);
	}
	write(STDERR_FILENO, buf, (len > 0) ? (size_t)len : 0);
}

// Scan the stack for words that resolve (via dladdr) to code in the MAIN oni
// binary — those are candidate return addresses = the real Oni call chain. This
// works on ARM where backtrace() can't unwind through optimized libc + the signal
// frame, and needs no gdb/repro. Noisy (locals holding code addresses show up
// too), but the true return addresses appear here in stack order. Resolve any
// module_off with: arm-linux-gnueabihf-addr2line -f -e build/oni <module_off>
static void ONiCrash_StackScan(uintptr_t sp)
{
	Dl_info		self;
	const char	*selfname = NULL;
	const void	*selfbase = NULL;
	uintptr_t	*p = (uintptr_t *)sp;
	char		buf[320];
	int			i, len, count = 0;

	if (sp == 0) return;
	if (dladdr((void *)&ONiCrash_StackScan, &self) && self.dli_fname) {
		selfname = self.dli_fname;
		selfbase = self.dli_fbase;
	}

	write(STDERR_FILENO, "  --- stack scan: candidate oni return addresses (top first) ---\n", 64);
	// Scan ~24KB of stack (6144 words). sp from the ucontext is normally valid.
	for (i = 0; i < 6144 && count < 48; i++) {
		uintptr_t	v = p[i];
		Dl_info		di;

		if (v < 0x1000) continue;
		if (!dladdr((void *)v, &di) || di.dli_fname == NULL) continue;
		// only report addresses inside the main oni binary (skip libc/gl4es/SDL)
		if (selfname == NULL || strcmp(di.dli_fname, selfname) != 0) continue;
		if (di.dli_sname == NULL) continue;

		len = snprintf(buf, sizeof(buf), "    [sp+0x%04x] %p  %s+0x%lx  module_off=0x%lx\n",
			(unsigned)(i * sizeof(uintptr_t)), (void *)v, di.dli_sname,
			(unsigned long)v - (unsigned long)di.dli_saddr,
			(unsigned long)v - (unsigned long)(selfbase ? selfbase : di.dli_fbase));
		write(STDERR_FILENO, buf, (len > 0) ? (size_t)len : 0);
		count++;
	}
}

static void ONiCrashHandler(int sig, siginfo_t *si, void *ucv)
{
	char	msg[160];
	int		len;
	void	*frames[64];
	int		n;

	len = snprintf(msg, sizeof(msg), "\n*** Oni caught signal %d, fault addr=%p ***\n",
		sig, (si != NULL) ? si->si_addr : NULL);
	write(STDERR_FILENO, msg, (len > 0) ? (size_t)len : 0);

#if defined(__arm__)
	if (ucv != NULL) {
		ucontext_t *uc = (ucontext_t *)ucv;
		// The crashing instruction (PC) and its caller (LR) — the most reliable
		// signal on ARM where stack unwinding via backtrace() often fails.
		ONiCrash_ReportAddr("PC", (void *)uc->uc_mcontext.arm_pc);
		ONiCrash_ReportAddr("LR", (void *)uc->uc_mcontext.arm_lr);
		ONiCrash_ReportAddr("R0", (void *)uc->uc_mcontext.arm_r0);
		ONiCrash_ReportAddr("R1", (void *)uc->uc_mcontext.arm_r1);
		// Walk the stack for oni return addresses (the real call chain).
		ONiCrash_StackScan((uintptr_t)uc->uc_mcontext.arm_sp);
	}
#endif

	// Best-effort glibc backtrace too (may be empty on ARM without unwind tables).
	n = backtrace(frames, 64);
	if (n > 1) {
		write(STDERR_FILENO, "  --- backtrace ---\n", 20);
		backtrace_symbols_fd(frames, n, STDERR_FILENO);
	}

	signal(sig, SIG_DFL);
	raise(sig);
}

static void __attribute__((constructor)) ONiInstallCrashHandler(void)
{
	struct sigaction sa;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	// ONI_NOCRASHHANDLER=1 leaves signals at default so the kernel writes a
	// core at the ORIGINAL fault (the printing handler otherwise runs first
	// and its own stack scan can fault, polluting the core)
	if (getenv("ONI_NOCRASHHANDLER") != NULL) {
		return;
	}

	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = ONiCrashHandler;
	sa.sa_flags = SA_SIGINFO | SA_RESTART;
	sigemptyset(&sa.sa_mask);

	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGABRT, &sa, NULL);
	sigaction(SIGBUS,  &sa, NULL);
	sigaction(SIGILL,  &sa, NULL);
	sigaction(SIGFPE,  &sa, NULL);
}

// ======================================================================
// bring-up sampling profiler (ONI_PROF=<hz>, e.g. ONI_PROF=397)
// ======================================================================
// SIGPROF fires on CPU time; the handler hashes the interrupted PC into a
// fixed table. ONiProf_MaybeDump (called from the platform pump) prints the
// hottest module offsets every ~15 s — resolve offline with
//   arm-linux-gnueabihf-addr2line -f -e build/oni <module_off>
#include <sys/time.h>

#define ONcProf_Slots 8192
static volatile uintptr_t	ONgProf_PC[ONcProf_Slots];
static volatile UUtUns32	ONgProf_Count[ONcProf_Slots];
static volatile UUtUns32	ONgProf_Total = 0, ONgProf_Missed = 0;
static uintptr_t			ONgProf_Base = 0;

static void ONiProf_Handler(int sig, siginfo_t *si, void *ucv)
{
	ucontext_t	*uc = (ucontext_t *)ucv;
	uintptr_t	 pc;
	UUtUns32	 h, i;
	(void)sig; (void)si;

#if defined(__arm__)
	pc = (uintptr_t)uc->uc_mcontext.arm_pc;
#else
	pc = 0;
#endif

	ONgProf_Total++;
	h = (UUtUns32)((pc >> 2) * 2654435761u) & (ONcProf_Slots - 1);
	for (i = 0; i < 16; i++)
	{
		UUtUns32 slot = (h + i) & (ONcProf_Slots - 1);
		if (ONgProf_PC[slot] == pc) { ONgProf_Count[slot]++; return; }
		if (ONgProf_PC[slot] == 0)  { ONgProf_PC[slot] = pc; ONgProf_Count[slot] = 1; return; }
	}
	ONgProf_Missed++;
}

static void ONiProf_MaybeStart(void)
{
	const char *e = getenv("ONI_PROF");
	struct sigaction sa;
	struct itimerval tv;
	int hz;
	Dl_info self;

	if (e == NULL) { return; }
	hz = atoi(e);
	if (hz < 10 || hz > 5000) { hz = 397; }

	if (dladdr((void *)&ONiProf_MaybeStart, &self)) {
		ONgProf_Base = (uintptr_t)self.dli_fbase;
	}

	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = ONiProf_Handler;
	sa.sa_flags = SA_SIGINFO | SA_RESTART;
	sigaction(SIGPROF, &sa, NULL);

	tv.it_interval.tv_sec = 0;
	tv.it_interval.tv_usec = 1000000 / hz;
	tv.it_value = tv.it_interval;
	setitimer(ITIMER_PROF, &tv, NULL);

	fprintf(stderr, "[prof] sampling at %d Hz (module base %p)\n", hz, (void *)ONgProf_Base);
}

void ONiProf_MaybeDump(void)
{
	static UUtUns32 last_total = 0;
	enum { kAgg = 96 };
	typedef struct { const char *name; const char *mod; uintptr_t rep_off; UUtUns32 n; } ONtProfAgg;
	ONtProfAgg agg[kAgg];
	UUtUns32 num_agg = 0;
	UUtUns32 i, j;

	if (ONgProf_Total == 0) { return; }
	if (ONgProf_Total - last_total < 4096) { return; }	/* ~10s at 397 Hz */
	last_total = ONgProf_Total;

	memset(agg, 0, sizeof(agg));

	// aggregate samples by resolved symbol (dladdr; -rdynamic exports the
	// main binary's non-static functions). Unresolved PCs group per module.
	for (i = 0; i < ONcProf_Slots; i++)
	{
		uintptr_t	 pc = ONgProf_PC[i];
		UUtUns32	 n  = ONgProf_Count[i];
		Dl_info		 di;
		const char	*name = "?", *mod = "?";
		uintptr_t	 off  = pc;

		if (n == 0) { continue; }

		if (dladdr((void *)pc, &di) && di.dli_fname != NULL)
		{
			mod = di.dli_fname;
			off = pc - (uintptr_t)di.dli_fbase;
			if (di.dli_sname != NULL) { name = di.dli_sname; }
		}

		// pointer compare is sound: dladdr returns stable symtab/link_map
		// strings, and unresolved entries share the "?" literal
		for (j = 0; j < num_agg; j++)
		{
			if (agg[j].name == name && agg[j].mod == mod) { agg[j].n += n; break; }
		}
		if (j == num_agg && num_agg < kAgg)
		{
			agg[num_agg].name    = name;
			agg[num_agg].mod     = mod;
			agg[num_agg].rep_off = off;
			agg[num_agg].n       = n;
			num_agg++;
		}
	}

	// sort by count (simple selection, small N)
	for (i = 0; i + 1 < num_agg; i++)
	{
		UUtUns32 best = i;
		for (j = i + 1; j < num_agg; j++) { if (agg[j].n > agg[best].n) { best = j; } }
		if (best != i)
		{
			ONtProfAgg t = agg[i];
			agg[i] = agg[best];
			agg[best] = t;
		}
	}

	fprintf(stderr, "[prof] === %u samples (%u missed) ===\n",
		(unsigned)ONgProf_Total, (unsigned)ONgProf_Missed);
	for (j = 0; j < num_agg && j < 22; j++)
	{
		const char *slash = strrchr(agg[j].mod, '/');
		fprintf(stderr, "[prof] %5.1f%% %-36s +0x%lx %s\n",
			100.0f * agg[j].n / ONgProf_Total, agg[j].name,
			(unsigned long)agg[j].rep_off, slash ? slash + 1 : agg[j].mod);
	}
}

#else /* ONI_SWITCH */
/* The android32 runtime's crash handler and the libnx watchdog own fault
   reporting on the Switch; the sampling profiler needs setitimer/dladdr,
   which newlib lacks. Both entry points stay as no-op stubs. */
static void ONiProf_MaybeStart(void) {}
void ONiProf_MaybeDump(void) {}
#endif /* ONI_SWITCH */

// ======================================================================
// defines
// ======================================================================
#define ONcMainWindowTitle	"ONI"
// Fallback window size used only if SDL cannot report a desktop mode.
#define ONcFallback_Width	640
#define ONcFallback_Height	480

// ======================================================================
// globals
// ======================================================================
// Mirrors of the Win32 platform globals. ONgPlatformData lives in Oni.c.
SDL_Window*		ONgSDLWindow   = NULL;
SDL_GLContext	ONgSDLGLContext = NULL;
FILE*			ONgErrorFile   = NULL;
UUtBool			ONgShiftDown   = UUcFalse;
static UUtBool	ONgHasFocus    = UUcTrue;

// ======================================================================
// key translation
// ======================================================================
// ----------------------------------------------------------------------
// Translate an SDL keysym (SDL_Keycode) to the engine's LIcKeyCode_* space.
// This mirrors the role of LIrPlatform_Win32_TranslateVirtualKey. It starts as
// a reasonable, correct-for-the-common-cases stub; numpad / IME / odd keys can
// be filled in during input bring-up.
static UUtUns32
ONiPlatform_SDL_TranslateKey(
	SDL_Keycode		inKey)
{
	// Printable ASCII (letters arrive lowercase from SDLK_*, which is what the
	// LIcKeyCode_* lowercase letter constants expect).
	if ((inKey >= 0x20) && (inKey < 0x7F)) {
		return (UUtUns32)inKey;
	}

	switch (inKey) {
		case SDLK_ESCAPE:		return LIcKeyCode_Escape;
		case SDLK_RETURN:		return LIcKeyCode_Return;
		case SDLK_KP_ENTER:		return LIcKeyCode_NumPadEnter;
		case SDLK_BACKSPACE:	return LIcKeyCode_BackSpace;
		case SDLK_TAB:			return LIcKeyCode_Tab;
		case SDLK_SPACE:		return LIcKeyCode_Space;

		case SDLK_F1:			return LIcKeyCode_F1;
		case SDLK_F2:			return LIcKeyCode_F2;
		case SDLK_F3:			return LIcKeyCode_F3;
		case SDLK_F4:			return LIcKeyCode_F4;
		case SDLK_F5:			return LIcKeyCode_F5;
		case SDLK_F6:			return LIcKeyCode_F6;
		case SDLK_F7:			return LIcKeyCode_F7;
		case SDLK_F8:			return LIcKeyCode_F8;
		case SDLK_F9:			return LIcKeyCode_F9;
		case SDLK_F10:			return LIcKeyCode_F10;
		case SDLK_F11:			return LIcKeyCode_F11;
		case SDLK_F12:			return LIcKeyCode_F12;

		case SDLK_CAPSLOCK:		return LIcKeyCode_CapsLock;
		case SDLK_LSHIFT:		return LIcKeyCode_LeftShift;
		case SDLK_RSHIFT:		return LIcKeyCode_RightShift;
		case SDLK_LCTRL:		return LIcKeyCode_LeftControl;
		case SDLK_RCTRL:		return LIcKeyCode_RightControl;
		case SDLK_LALT:			return LIcKeyCode_LeftAlt;
		case SDLK_RALT:			return LIcKeyCode_RightAlt;
		case SDLK_LGUI:			return LIcKeyCode_LeftWindowsKey;
		case SDLK_RGUI:			return LIcKeyCode_RightWindowsKey;

		case SDLK_INSERT:		return LIcKeyCode_Insert;
		case SDLK_HOME:			return LIcKeyCode_Home;
		case SDLK_PAGEUP:		return LIcKeyCode_PageUp;
		case SDLK_DELETE:		return LIcKeyCode_Delete;
		case SDLK_END:			return LIcKeyCode_End;
		case SDLK_PAGEDOWN:		return LIcKeyCode_PageDown;

		case SDLK_UP:			return LIcKeyCode_UpArrow;
		case SDLK_LEFT:			return LIcKeyCode_LeftArrow;
		case SDLK_DOWN:			return LIcKeyCode_DownArrow;
		case SDLK_RIGHT:		return LIcKeyCode_RightArrow;

		default:				return LIcKeyCode_None;
	}
}

// ======================================================================
// event handling
// ======================================================================
// ----------------------------------------------------------------------
static void
ONiHandleMouseButton(
	const SDL_Event		*inEvent,
	UUtBool				inDown)
{
	LItInputEventType	event_type = LIcInputEvent_None;
	IMtPoint2D			mouse_pos;

	switch (inEvent->button.button) {
		case SDL_BUTTON_LEFT:
			event_type = inDown ? LIcInputEvent_LMouseDown : LIcInputEvent_LMouseUp;
			break;
		case SDL_BUTTON_RIGHT:
			event_type = inDown ? LIcInputEvent_RMouseDown : LIcInputEvent_RMouseUp;
			break;
		case SDL_BUTTON_MIDDLE:
			event_type = inDown ? LIcInputEvent_MMouseDown : LIcInputEvent_MMouseUp;
			break;
		default:
			return;
	}

	mouse_pos.x = (UUtInt16)inEvent->button.x;
	mouse_pos.y = (UUtInt16)inEvent->button.y;
	LIrInputEvent_Add(event_type, &mouse_pos, 0, 0);
}

// ----------------------------------------------------------------------
static void
ONiHandleMouseMotion(
	const SDL_Event		*inEvent)
{
	IMtPoint2D			mouse_pos;

	mouse_pos.x = (UUtInt16)inEvent->motion.x;
	mouse_pos.y = (UUtInt16)inEvent->motion.y;
	LIrInputEvent_Add(LIcInputEvent_MouseMove, &mouse_pos, 0, 0);
}

// ----------------------------------------------------------------------
static void
ONiHandleKey(
	const SDL_Event		*inEvent,
	UUtBool				inDown)
{
	UUtUns32			key;
	UUtUns32			modifiers = 0;
	SDL_Keymod			mod = SDL_GetModState();

	key = ONiPlatform_SDL_TranslateKey(inEvent->key.keysym.sym);

	// Keep the Win32-style shift bookkeeping that Oni.c / the game logic reads.
	if (inEvent->key.keysym.sym == SDLK_LSHIFT ||
		inEvent->key.keysym.sym == SDLK_RSHIFT) {
		ONgShiftDown = inDown;
	}

	// NOTE: the engine's LIrInputEvent_Add modifier bits are the Win32 MK_*
	// values (see Oni_Platform_Win32.c). The full mapping belongs in the
	// LocalInput SDL backend; here we forward a minimal best-effort value.
	if (mod & KMOD_SHIFT)	modifiers |= 0x0004; /* MK_SHIFT */
	if (mod & KMOD_CTRL)	modifiers |= 0x0008; /* MK_CONTROL */

	LIrInputEvent_Add(
		inDown ? LIcInputEvent_KeyDown : LIcInputEvent_KeyUp,
		NULL,
		key,
		modifiers);
}

// ======================================================================
// cursor bring-up helper
// ======================================================================
// Control translation is owned ENTIRELY by gptokeyb (configured in the
// launcher .gptk): it injects real OS mouse + keyboard events for the pad
// (dpad/analog -> mouse motion, L2/R2 -> mouse buttons, face/shoulder ->
// keys, Start -> Enter, Back -> Esc). Oni's platform layer just translates
// those real SDL_MOUSE*/SDL_KEY* events into engine input events (see
// ONiHandleMouseMotion / ONiHandleMouseButton / ONiHandleKey above).
//
// We do NOT read the joystick directly or synthesize any input here — doing
// so double-fired every button (once from this layer, once from gptokeyb)
// and made cursor/clicks erratic. The one thing we still do is warp the OS
// cursor to screen centre ONCE at startup: gptokeyb delivers *relative*
// motion, so without this the cursor sits at (0,0) with its -16,-16 hotspot
// offscreen and appears invisible until nudged far enough. This is cursor
// initialisation, not a control binding. (A full SDL control layer that
// replaces gptokeyb would live here instead.)
static UUtBool	ONgCursorCentered = UUcFalse;

static void
ONiCursor_CenterOnce(
	void)
{
	int	win_w = 0, win_h = 0;

	if (ONgCursorCentered) { return; }
	if (ONgSDLWindow == NULL) { return; }

	SDL_GetWindowSize(ONgSDLWindow, &win_w, &win_h);
	if (win_w <= 0 || win_h <= 0) { return; }

	SDL_WarpMouseInWindow(ONgSDLWindow, win_w / 2, win_h / 2);
	ONgCursorCentered = UUcTrue;
}

// Called from BOTH SDL event pumps (main loop + the LI backend's modal-menu
// pump). Kept as a stable entry point; now only ensures the cursor is
// visible and services the sampling profiler.
void
ONrPlatform_VirtualMouse_Tick(
	void)
{
	ONiCursor_CenterOnce();
	ONiProf_MaybeDump();
}

// Pad events are handled entirely by gptokeyb; this remains as a no-op entry
// point so the event pumps can keep calling it without #ifdefs.
void
ONrPlatform_PadEvent(
	const SDL_Event		*inEvent)
{
	(void)inEvent;
}

// ======================================================================
// window creation
// ======================================================================
// ----------------------------------------------------------------------
static UUtError
ONiPlatform_CreateWindow(
	ONtPlatformData		*ioPlatformData)
{
	SDL_DisplayMode		mode;
	int					width  = ONcFallback_Width;
	int					height = ONcFallback_Height;

	if (SDL_GetDesktopDisplayMode(0, &mode) == 0) {
		width  = mode.w;
		height = mode.h;
	}

	// ONI_WIN=WxH creates the window at a fixed size up front. The renderer
	// resizes the window to the game resolution (640x480) in
	// gl_platform_initialize; on fbdev-style EGL (SDL "mali" driver) a
	// mid-session resize can wedge presentation, so matching sizes here
	// avoids the resize entirely.
	{
		const char *ws = getenv("ONI_WIN");
		if (ws != NULL) {
			int ww = 0, wh = 0;
			if (sscanf(ws, "%dx%d", &ww, &wh) == 2 && ww > 0 && wh > 0) {
				width  = ww;
				height = wh;
			}
		}
	}

	// Request a GL context up front. The OpenGL draw engine's context shim
	// (replacement for gl_mswindows.c) uses SDL_GL_CreateContext / SDL_GL_SwapWindow
	// against this window.
	//
	// Oni's renderer is fixed-function OpenGL 1.x, translated to GLES2 by gl4es
	// on the device. gl4es issues GLES2 calls into whatever context SDL makes
	// current, so the context MUST be ES 2.0 there: a desktop-GL request on
	// KMSDRM/EGL quietly yields a GLES1 context in which every GLES2 entry point
	// (glCreateShader, ...) fails silently (that was the FPE shader "(null)"
	// crash). ES2 is therefore the DEFAULT. Env-selectable without a rebuild:
	//   (unset) / ONI_GLES=1 -> request a GLES2 context (device/gl4es default)
	//   ONI_GLCOMPAT=1       -> desktop compatibility profile (desktop-mesa/X11
	//                           test environments)
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, getenv("ONI_GLDEPTH16") ? 16 : 24);
	if (getenv("ONI_GLCOMPAT") != NULL) {
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
			SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
	} else {
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
	}

	// Fullscreen mode is configurable via the ONI_FULLSCREEN env var so it can be
	// tuned per device WITHOUT rebuilding (armhf rebuilds are slow under QEMU):
	//   unset / "0" / "none"  -> plain windowed GL window   (default; safest on a
	//                            bare KMSDRM device with no window manager — SDL
	//                            presents the single surface fullscreen anyway)
	//   "real" / "1"          -> SDL_WINDOW_FULLSCREEN       (real video mode-set;
	//                            the usual choice on PortMaster/KMSDRM)
	//   "desktop"             -> SDL_WINDOW_FULLSCREEN_DESKTOP (needs a desktop/WM)
	// SDL_WINDOW_FULLSCREEN_DESKTOP was the previous hardcoded value and fails on
	// devices with no WM/DE (it queries + fake-fullscreens against "the desktop").
	{
		Uint32			window_flags = SDL_WINDOW_OPENGL;
		const char		*fs = getenv("ONI_FULLSCREEN");

		if (fs != NULL) {
			if (strcmp(fs, "real") == 0 || strcmp(fs, "1") == 0) {
				window_flags |= SDL_WINDOW_FULLSCREEN;
			} else if (strcmp(fs, "desktop") == 0) {
				window_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
			}
			// "0" / "none" / anything else -> windowed (flag unchanged)
		}

		fprintf(stderr, "[gl] SDL_CreateWindow(%dx%d flags=0x%x)...\n", width, height, window_flags);
		ONgSDLWindow = SDL_CreateWindow(
			ONcMainWindowTitle,
			SDL_WINDOWPOS_CENTERED,
			SDL_WINDOWPOS_CENTERED,
			width,
			height,
			window_flags);

		// If a fullscreen mode was requested and failed (common on bare devices),
		// retry with a plain windowed GL window rather than giving up.
		if (ONgSDLWindow == NULL && (window_flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP))) {
			fprintf(stderr, "Oni: fullscreen SDL_CreateWindow failed (%s); retrying windowed\n", SDL_GetError());
			ONgSDLWindow = SDL_CreateWindow(
				ONcMainWindowTitle,
				SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
				width, height, SDL_WINDOW_OPENGL);
		}
	}

	if (ONgSDLWindow == NULL) {
		fprintf(stderr, "Oni: SDL_CreateWindow failed: %s\n", SDL_GetError());
		return UUcError_Generic;
	}
	fprintf(stderr, "[gl] window created (%p)\n", (void*)ONgSDLWindow);

	// The renderer's context shim (gl_sdl.c / gl_platform_initialize) owns the GL
	// context. Creating a second context here on the same window was redundant and
	// left conflicting current-context state; the ONI_PLATCTX env var can re-enable
	// it for A/B testing, but by default we skip it and let the renderer create it.
	if (getenv("ONI_PLATCTX") != NULL) {
		fprintf(stderr, "[gl] SDL_GL_CreateContext (platform)...\n");
		ONgSDLGLContext = SDL_GL_CreateContext(ONgSDLWindow);
		fprintf(stderr, "[gl] platform context = %p (%s)\n",
			(void*)ONgSDLGLContext, ONgSDLGLContext ? "ok" : SDL_GetError());
	} else {
		ONgSDLGLContext = NULL;
	}

	SDL_ShowCursor(SDL_DISABLE);

	ioPlatformData->gameWindow = (UUtWindow)ONgSDLWindow;

	return UUcError_None;
}

// ======================================================================
// ONrPlatform_* interface (see Oni_Platform.h)
// ======================================================================
// ----------------------------------------------------------------------
UUtError
ONrPlatform_Initialize(
	ONtPlatformData			*outPlatformData)
{
	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER) != 0) {
		fprintf(stderr, "Oni: SDL_Init failed: %s\n", SDL_GetError());
		return UUcError_Generic;
	}

	fprintf(stderr, "[gl] SDL video driver: %s\n", SDL_GetCurrentVideoDriver());

	ONiProf_MaybeStart();

	// The pad is handled by gptokeyb (real SDL mouse/keyboard events); we do
	// not open the joystick here — reading it directly double-fired inputs.

	outPlatformData->appInstance = NULL;

	return ONiPlatform_CreateWindow(outPlatformData);
}

// ----------------------------------------------------------------------
UUtBool
ONrPlatform_IsForegroundApp(
	void)
{
	return ONgHasFocus;
}

// ----------------------------------------------------------------------
void
ONrPlatform_Terminate(
	void)
{
	if (ONgSDLGLContext != NULL) {
		SDL_GL_DeleteContext(ONgSDLGLContext);
		ONgSDLGLContext = NULL;
	}
	if (ONgSDLWindow != NULL) {
		SDL_DestroyWindow(ONgSDLWindow);
		ONgSDLWindow = NULL;
	}
	if (ONgErrorFile != NULL) {
		fclose(ONgErrorFile);
		ONgErrorFile = NULL;
	}

	SDL_Quit();
}

// ----------------------------------------------------------------------
// Pump the SDL event queue and translate into engine input events. This is the
// SDL equivalent of the Win32 message pump (ONiPlatform_WindowProc was driven
// by the OS; here we poll explicitly each frame).
void
ONrPlatform_Update(
	void)
{
	SDL_Event	event;

	while (SDL_PollEvent(&event)) {
		switch (event.type) {
			case SDL_QUIT:
				// Ask the game to terminate cleanly.
				ONgTerminateGame = UUcTrue;
				break;

			case SDL_KEYDOWN:
				ONiHandleKey(&event, UUcTrue);
				break;
			case SDL_KEYUP:
				ONiHandleKey(&event, UUcFalse);
				break;

			case SDL_MOUSEMOTION:
				ONiHandleMouseMotion(&event);
				break;
			case SDL_MOUSEBUTTONDOWN:
				ONiHandleMouseButton(&event, UUcTrue);
				break;
			case SDL_MOUSEBUTTONUP:
				ONiHandleMouseButton(&event, UUcFalse);
				break;

			// pad events are translated by gptokeyb into the mouse/keyboard
			// events handled above; nothing to do with raw joystick events

			case SDL_WINDOWEVENT:
				switch (event.window.event) {
					case SDL_WINDOWEVENT_FOCUS_GAINED:
						ONgHasFocus = UUcTrue;
						LIrGameIsActive(UUcTrue);
						break;
					case SDL_WINDOWEVENT_FOCUS_LOST:
						ONgHasFocus = UUcFalse;
						LIrGameIsActive(UUcFalse);
						break;
					default:
						break;
				}
				break;

			default:
				break;
		}
	}

	// ensure the cursor is visible + service the profiler
	ONrPlatform_VirtualMouse_Tick();
}

// ----------------------------------------------------------------------
void
ONrPlatform_ErrorHandler(
	UUtError			theError,
	char				*debugDescription,
	UUtInt32			userDescriptionRef,
	char				*message)
{
	if (ONgErrorFile == NULL) {
		ONgErrorFile = UUrFOpen("oniErr.txt", "wb");
	}

	if (ONgErrorFile != NULL) {
		fprintf(ONgErrorFile, "InternalError: %s, %s\n",
			debugDescription ? debugDescription : "(null)",
			message ? message : "(null)");
		fflush(ONgErrorFile);
	}

	(void)theError;
	(void)userDescriptionRef;
}

// ----------------------------------------------------------------------
// Present-buffer helper kept for parity with the Win32 file (no-op here; the
// OpenGL draw engine performs SDL_GL_SwapWindow in its platform shim).
void
ONrPlatform_CopyAkiraToScreen(
	UUtUns16	inBufferWidth,
	UUtUns16	inBufferHeight,
	UUtUns16	inRowBytes,
	UUtUns16*	inBaseAdddr)
{
	(void)inBufferWidth;
	(void)inBufferHeight;
	(void)inRowBytes;
	(void)inBaseAdddr;
}
