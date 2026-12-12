/*
	gl_sdl.c
	SDL2 replacement for gl_mswindows.c
	2026-07-01

	Provides the platform-specific GL context / window / gamma functions that
	gl_mswindows.c supplied on Win32.  Compiled only on Linux (UUmPlatform_Linux).

	Function inventory (mirrors gl_mswindows.c non-static exports):
	  M3rSetGamma                    -- implemented (SDL_SetWindowGammaRamp)
	  gl_platform_initialize         -- implemented (SDL_GL_CreateContext)
	  gl_platform_dispose            -- implemented (SDL_GL_DeleteContext)
	  gl_display_back_buffer         -- implemented (SDL_GL_SwapWindow)
	  gl_matrox_display_back_buffer  -- implemented (same as gl_display_back_buffer)
	  gl_enumerate_valid_display_modes -- implemented (static candidate list)

	SDL_Window* source:
	  ONgPlatformData.gameWindow is UUtWindow = void* on Linux.
	  Oni_Platform_SDL.c stores the SDL_Window* there during ONrPlatform_Initialize.
	  We cast it to SDL_Window* wherever we need it.
	  The SDL_GLContext is stored in gl->gl_context (void*) and
	  gl->sdl_window mirrors ONgPlatformData.gameWindow for convenience.

	GL API loading:
	  GL_LOAD_API_DYNAMICALLY is NOT defined on Linux (gl_engine.h guards it to
	  Win32 only), so all GL_FXN() / WGL_FXN() macros expand to plain function
	  calls and no dynamic loading is needed.  gl_load_opengl_dll() is therefore
	  never called on Linux and we do not provide it here.
*/

#ifdef __ONADA__

#if defined(UUmPlatform) && (UUmPlatform == UUmPlatform_Linux)

/*---------- includes */

#include <SDL2/SDL.h>
#include <math.h>
#include <string.h>

#include "gl_engine.h"
#include "Oni_Platform.h"
#include "Oni_Persistance.h"
#include "BFW_Timer.h"

/*---------- constants */

/* Candidate resolutions to probe (mirrors gl_mswindows.c list) */
static M3tDisplayMode desired_display_mode_list[] = {
	{640,  480,  16, 0},
	{800,  600,  16, 0},
	{1024, 768,  16, 0},
	{1152, 864,  16, 0},
	{1600, 1200, 16, 0},
	{1920, 1080, 16, 0},
	{640,  480,  32, 0},
	{800,  600,  32, 0},
	{1024, 768,  32, 0},
	{1152, 864,  32, 0},
	{1600, 1200, 32, 0},
	{1920, 1080, 32, 0}
};

/*---------- statics */

/* Saved original gamma ramp so we can restore it on exit */
static Uint16 original_gamma_ramp[256 * 3];
static boolean gamma_ramp_saved = FALSE;

/*---------- helpers */

/* Return the SDL_Window* stored by the platform layer */
static SDL_Window *sdl_window_get(void)
{
	/* gl->sdl_window is kept in sync by gl_platform_initialize;
	   fall back to ONgPlatformData.gameWindow (the canonical store). */
	if (gl && gl->sdl_window)
		return (SDL_Window *)gl->sdl_window;
	return (SDL_Window *)ONgPlatformData.gameWindow;
}

/*---------- code */

/* -------------------------------------------------------------------------
 * M3rSetGamma
 * Apply a gamma correction value to the SDL window's gamma ramp.
 * power curve mirrors the Win32 implementation exactly.
 * ------------------------------------------------------------------------- */
void M3rSetGamma(
	float inGamma)
{
	float power = 0.4f + (1.2f * (1.f - inGamma));
	SDL_Window *win = sdl_window_get();

	if (!gamma_ramp_saved || !win)
		return;

	{
		int itr;
		Uint16 new_ramp[256 * 3];

		for (itr = 0; itr < (256 * 3); itr++)
		{
			float value = original_gamma_ramp[itr] / (float)0xFFFF;
			value = (float)pow((double)value, (double)power);
			/* clamp to [0, 0xFFFF] */
			if (value < 0.f) value = 0.f;
			if (value > 1.f) value = 1.f;
			new_ramp[itr] = (Uint16)(value * (float)0xFFFF);
		}
		SDL_SetWindowGammaRamp(win,
			new_ramp,
			new_ramp + 256,
			new_ramp + 512);
	}

	return;
}

/* -------------------------------------------------------------------------
 * Internal: save then apply the startup gamma ramp
 * ------------------------------------------------------------------------- */
static void SetupGammaTable(void)
{
	SDL_Window *win = sdl_window_get();

	if (!win)
		return;

	if (SDL_GetWindowGammaRamp(win,
			original_gamma_ramp,
			original_gamma_ramp + 256,
			original_gamma_ramp + 512) == 0)
	{
		gamma_ramp_saved = TRUE;
		UUrStartupMessage("SDL gamma ramp saved; applying startup gamma");
		M3rSetGamma(ONrPersist_GetGamma());
	}
	else
	{
		UUrStartupMessage("SDL_GetWindowGammaRamp failed: %s", SDL_GetError());
	}

	return;
}

/* -------------------------------------------------------------------------
 * Internal: restore original gamma ramp on shutdown
 * ------------------------------------------------------------------------- */
static void RestoreGammaTable(void)
{
	SDL_Window *win = sdl_window_get();

	if (!gamma_ramp_saved || !win)
		return;

	SDL_SetWindowGammaRamp(win,
		original_gamma_ramp,
		original_gamma_ramp + 256,
		original_gamma_ramp + 512);

	return;
}

/* -------------------------------------------------------------------------
 * gl_platform_initialize
 * Create (or re-use) the SDL GL context for the current width/height/depth.
 * Called both at startup and on resolution changes.
 * ------------------------------------------------------------------------- */
UUtBool gl_platform_initialize(void)
{
	UUtBool success = UUcTrue;
	SDL_Window *win = (SDL_Window *)ONgPlatformData.gameWindow;

	static word current_width  = 0;
	static word current_height = 0;
	static word current_depth  = 0;

	word width  = gl->display_mode.width;
	word height = gl->display_mode.height;
	word depth  = gl->display_mode.bitDepth;

	if (!win)
	{
		UUrDebuggerMessage("gl_platform_initialize: no SDL window (gameWindow is NULL)");
		success = UUcFalse;
	}

	if (success)
	{
		/* Store window pointer in gl struct for convenience */
		gl->sdl_window = (void *)win;

		/* Handle resolution change: resize the window */
		if ((width != current_width) || (height != current_height))
		{
			SDL_SetWindowSize(win, (int)width, (int)height);
		}

		/* Create GL context if we don't have one yet */
		if (!gl->gl_context)
		{
			/* Context profile/version. The device target (KMSDRM + gl4es over a
			   GLES2-only GPU driver) needs an ES 2.0 context: gl4es issues GLES2
			   calls into whatever context SDL makes current, and requesting a
			   desktop 1.x context on KMSDRM/EGL yields a GLES1 context in which
			   every GLES2 entry point (glCreateShader, ...) fails silently.
			   ONI_GLCOMPAT=1 restores the desktop compatibility 1.4 request for
			   desktop-mesa/X11 test environments. */
			if (getenv("ONI_GLCOMPAT") != NULL)
			{
				SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
					SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
				SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 1);
				SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 4);
			}
			else
			{
				SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
					SDL_GL_CONTEXT_PROFILE_ES);
				SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
				SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
			}
			SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

			if (depth == 16)
			{
				SDL_GL_SetAttribute(SDL_GL_RED_SIZE,   5);
				SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 6);
				SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,  5);
				SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
			}
			else /* 32 */
			{
				SDL_GL_SetAttribute(SDL_GL_RED_SIZE,   8);
				SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
				SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,  8);
				SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
			}

			fprintf(stderr, "[gl] gl_platform_initialize: SDL_GL_CreateContext(win=%p depth=%d)...\n", (void*)win, (int)depth);
			gl->gl_context = (void *)SDL_GL_CreateContext(win);
			fprintf(stderr, "[gl] engine context = %p\n", gl->gl_context);

			if (!gl->gl_context)
			{
				/* Retry at 16-bit if we asked for 32 */
				if (depth != 16)
				{
					UUrDebuggerMessage("SDL_GL_CreateContext 32-bit failed (%s); trying 16-bit", SDL_GetError());
					SDL_GL_SetAttribute(SDL_GL_RED_SIZE,   5);
					SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 6);
					SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,  5);
					SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
					gl->gl_context = (void *)SDL_GL_CreateContext(win);
					if (gl->gl_context)
					{
						gl->display_mode.bitDepth = depth = 16;
					}
				}
			}

			if (!gl->gl_context)
			{
				UUrDebuggerMessage("SDL_GL_CreateContext failed: %s", SDL_GetError());
				success = UUcFalse;
			}
			else
			{
				UUrStartupMessage("SDL GL context created (depth=%d)", (int)depth);

				if (SDL_GL_MakeCurrent(win, (SDL_GLContext)gl->gl_context) != 0)
				{
					UUrDebuggerMessage("SDL_GL_MakeCurrent failed: %s", SDL_GetError());
					success = UUcFalse;
				}
				else
				{
					fprintf(stderr, "[gl] SDL_GL_MakeCurrent ok; querying GL...\n");
					fprintf(stderr, "[gl] GL_VERSION=%s GL_RENDERER=%s\n",
						(const char*)glGetString(GL_VERSION),
						(const char*)glGetString(GL_RENDERER));
					/* vsync. ONI_SWAP overrides: "0" immediate, "1" vsync,
					   "-1"/unset previous behaviour (adaptive, then vsync).
					   Adaptive (-1) is suspect on fbdev-style EGL — the
					   panel froze after the first swap with it enabled. */
					{
						const char *sw = getenv("ONI_SWAP");
						int want = (sw != NULL) ? atoi(sw) : -1;
						int rc = SDL_GL_SetSwapInterval(want);
						if (rc != 0 && want == -1)
						{
							rc = SDL_GL_SetSwapInterval(1);
							want = 1;
						}
						gl->gl_vsync_enabled = (rc == 0 && want != 0) ? TRUE : FALSE;
						UUrStartupMessage("swap interval %d (%s)", want,
							(rc == 0) ? "ok" : SDL_GetError());
					}

					/* Save and apply gamma */
					SetupGammaTable();
				}
			}
		}
		else
		{
			/* Context already exists; just re-make-current (matches Win32 behaviour
			   where wglMakeCurrent is called on every resolution switch path) */
			if (SDL_GL_MakeCurrent(win, (SDL_GLContext)gl->gl_context) != 0)
			{
				UUrDebuggerMessage("SDL_GL_MakeCurrent (re-bind) failed: %s", SDL_GetError());
				success = UUcFalse;
			}
		}
	}

	if (!success)
	{
		AUrMessageBox(AUcMBType_OK,
			"Failed to initialize OpenGL contexts; Oni will now exit.");
		exit(0);
	}
	else
	{
		current_width  = gl->display_mode.width;
		current_height = gl->display_mode.height;
		current_depth  = gl->display_mode.bitDepth;
	}

	return success;
}

/* -------------------------------------------------------------------------
 * gl_platform_dispose
 * Tear down the SDL GL context and restore gamma.
 * ------------------------------------------------------------------------- */
void gl_platform_dispose(void)
{
	SDL_Window *win = sdl_window_get();

	RestoreGammaTable();

	if (gl->gl_context)
	{
		SDL_GL_MakeCurrent(win, NULL);
		SDL_GL_DeleteContext((SDL_GLContext)gl->gl_context);
		gl->gl_context = NULL;
	}

	gl->sdl_window = NULL;

	return;
}

/* -------------------------------------------------------------------------
 * gl_display_back_buffer
 * Present the back buffer to the screen.
 * ------------------------------------------------------------------------- */
void gl_display_back_buffer(void)
{
	SDL_Window *win = sdl_window_get();

	if (win)
	{
		/* SDL swaps via EGL directly, BYPASSING gl4es — so gl4es never gets
		   to flush draws it is still holding. Without this flush the tail of
		   the frame (drawn last: the WM cursor) reliably missed every
		   presented frame on device while showing up in glReadPixels dumps
		   (which force a flush). glFlush goes THROUGH gl4es and drains its
		   pending work onto the back buffer before the swap. */
		static int perf_on = -1;
		if (perf_on == -1) { perf_on = (getenv("ONI_PERF") != NULL) ? 1 : 0; }

		if (perf_on)
		{
			/* split flush (GPU catch-up) from swap (present/vsync stall) */
			static UUtInt64 acc_flush = 0, acc_swap = 0;
			static UUtUns32 n = 0;
			UUtInt64 t0 = UUrMachineTime_High(), t1, t2;

			glFlush();
			t1 = UUrMachineTime_High();
			SDL_GL_SwapWindow(win);
			t2 = UUrMachineTime_High();

			acc_flush += t1 - t0;
			acc_swap  += t2 - t1;
			if (++n >= 256)
			{
				fprintf(stderr, "[perf] gl: flush %.1f ms, swap %.1f ms (avg of %u)\n",
					(float)(acc_flush / n) / 1e6f, (float)(acc_swap / n) / 1e6f, n);
				acc_flush = acc_swap = 0;
				n = 0;
			}
		}
		else
		{
			glFlush();
			SDL_GL_SwapWindow(win);
		}
	}

	return;
}

/* -------------------------------------------------------------------------
 * gl_matrox_display_back_buffer
 * On Windows this was a workaround for Matrox G400 cards that required
 * re-calling wglMakeCurrent before SwapBuffers.  On Linux/SDL2 there is no
 * equivalent quirk, so we just swap normally.
 * ------------------------------------------------------------------------- */
void gl_matrox_display_back_buffer(void)
{
	gl_display_back_buffer();
	return;
}

/* -------------------------------------------------------------------------
 * gl_enumerate_valid_display_modes
 * Return a list of display modes the engine can use.
 * On Windows this was validated against ChangeDisplaySettings(CDS_TEST).
 * On Linux/SDL2 we query SDL_GetDisplayMode against display 0 and accept
 * any mode whose resolution and depth are available.  As a safe fallback we
 * also accept every mode in the candidate list unconditionally -- Oni will
 * not crash if we report a mode the display doesn't support (it will just
 * render at a different resolution), and PortMaster devices typically run
 * full-screen anyway.
 * ------------------------------------------------------------------------- */
/* Report the display's native resolution (desktop mode of display 0).
 * Returns UUcFalse if SDL can't tell us. Used both to enumerate a native
 * display mode and to auto-select it so the 3D play area fills the screen
 * (the menu stays authored-for-640x480). On a real 640x480 panel this
 * returns 640x480 and nothing changes. */
UUtBool gl_platform_get_native_resolution(UUtUns16 *outW, UUtUns16 *outH)
{
	SDL_DisplayMode mode;
	if (SDL_GetDesktopDisplayMode(0, &mode) == 0 && mode.w > 0 && mode.h > 0)
	{
		if (outW) { *outW = (UUtUns16)mode.w; }
		if (outH) { *outH = (UUtUns16)mode.h; }
		return UUcTrue;
	}
	return UUcFalse;
}

int gl_enumerate_valid_display_modes(
	M3tDisplayMode display_mode_list[M3cMaxDisplayModes])
{
	int n = (int)(sizeof(desired_display_mode_list) /
	              sizeof(desired_display_mode_list[0]));
	int i;
	int num_valid = 0;

	/* Prepend the display's native resolution (16 and 32 bit) so the engine
	   can select it. Skipped when it is 640x480 (already in the list). */
	{
		UUtUns16 nw = 0, nh = 0;
		if (gl_platform_get_native_resolution(&nw, &nh) &&
		    !(nw == 640 && nh == 480))
		{
			display_mode_list[num_valid].width        = nw;
			display_mode_list[num_valid].height       = nh;
			display_mode_list[num_valid].bitDepth     = 16;
			display_mode_list[num_valid].platformData = 0;
			num_valid++;
			if (num_valid < M3cMaxDisplayModes)
			{
				display_mode_list[num_valid].width        = nw;
				display_mode_list[num_valid].height       = nh;
				display_mode_list[num_valid].bitDepth     = 32;
				display_mode_list[num_valid].platformData = 0;
				num_valid++;
			}
		}
	}

	for (i = 0; i < n && num_valid < M3cMaxDisplayModes; i++)
	{
		word w     = desired_display_mode_list[i].width;
		word h     = desired_display_mode_list[i].height;
		word depth = desired_display_mode_list[i].bitDepth;
		int num_sdl_modes = SDL_GetNumDisplayModes(0);
		int j;
		boolean found = FALSE;

		for (j = 0; j < num_sdl_modes; j++)
		{
			SDL_DisplayMode mode;
			if (SDL_GetDisplayMode(0, j, &mode) == 0)
			{
				int bpp = SDL_BITSPERPIXEL(mode.format);
				if ((int)mode.w == (int)w &&
				    (int)mode.h == (int)h &&
				    bpp >= (int)depth)
				{
					found = TRUE;
					break;
				}
			}
		}

		/* If SDL mode enumeration failed entirely, accept the candidates */
		if (num_sdl_modes <= 0)
			found = TRUE;

		if (found)
		{
			display_mode_list[num_valid++] = desired_display_mode_list[i];
		}
	}

	/* Guarantee at least 640x480x16 so the engine always has something */
	if (num_valid == 0 && M3cMaxDisplayModes > 0)
	{
		display_mode_list[0].width    = 640;
		display_mode_list[0].height   = 480;
		display_mode_list[0].bitDepth = 16;
		display_mode_list[0].platformData = 0;
		num_valid = 1;
	}

	return num_valid;
}

#endif /* UUmPlatform == UUmPlatform_Linux */

#endif /* __ONADA__ */
