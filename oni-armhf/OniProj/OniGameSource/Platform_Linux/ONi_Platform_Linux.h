#pragma once

/*
	FILE:	ONi_Platform_Linux.h

	PURPOSE: Linux / SDL2 platform header for Oni.

	This is the Linux sibling of Platform_Win32/ONi_Platform_Win32.h and
	Platform_MacOS/ONi_Platform_Mac.h. It is pulled in by Oni_Platform.h when
	UUmPlatform == UUmPlatform_Linux.

	Copyright (c) 2026 Cronocide. MIT License — see COPYRIGHT at the repo root.
	(Original port file; contains no Bungie-authored code.)
*/

#ifndef ONI_PLATFORM_LINUX_H
#define ONI_PLATFORM_LINUX_H

/*
 * Nothing platform-specific needs to be declared to the rest of the game here.
 * UUtWindow / UUtAppInstance are defined as void* in BFW.h for Linux. The SDL
 * window handle is stored as a void* (SDL_Window*) inside ONtPlatformData.
 *
 * SDL is intentionally NOT included here so that every translation unit that
 * pulls in Oni_Platform.h does not gain a hard dependency on the SDL headers.
 * The implementation file (Oni_Platform_SDL.c) includes <SDL2/SDL.h> directly.
 */

#endif /* ONI_PLATFORM_LINUX_H */
