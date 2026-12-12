// ======================================================================
// BFW_LI_Platform_Linux.h
//
// Linux / SDL2 sibling of BFW_LI_Platform_Win32.h.
// Only exposes the one platform-specific symbol that cross-file callers
// need: the SDL keycode -> LIcKeyCode_* translator.  All other symbols
// exported to the rest of the game are declared in BFW_LI_Platform.h.
// ======================================================================
#ifndef BFW_LI_PLATFORM_LINUX_H
#define BFW_LI_PLATFORM_LINUX_H

// ======================================================================
// prototypes
// ======================================================================

/*
 * Translate an SDL_Keycode (or SDL_Scancode mapped via SDL_GetKeyFromScancode)
 * to the engine's LIcKeyCode_* value.  Returns LIcKeyCode_None (0) for
 * unknown / unmapped keys.
 *
 * This mirrors LIrPlatform_Win32_TranslateVirtualKey() on Win32.
 * It is also used by the key-state query (LIrPlatform_TestKey) to build
 * the reverse map: LIcKeyCode_* -> SDL_Scancode.
 */
UUtUns32
LIrPlatform_Linux_TranslateSDLKey(
	SDL_Keycode inKey);

// ======================================================================
#endif /* BFW_LI_PLATFORM_LINUX_H */
