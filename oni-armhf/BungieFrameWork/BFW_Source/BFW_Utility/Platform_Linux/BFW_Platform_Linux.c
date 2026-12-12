/*
 * FILE:    BFW_Platform_Linux.c
 *
 * AUTHOR:  Port agent (2026-07-01)
 *
 * PURPOSE: Linux/armhf platform backend for BFW_Utility.
 *          Implements the same interface as BFW_Platform_Win32.c /
 *          BFW_Platform_MacOS.c:
 *
 *            UUrPlatform_Initialize / Terminate / Idle / Report
 *            UUrPlatform_MameAndDestroy
 *            UUrPlatform_SIMD_Initialize / SIMD_IsPresent / SIMD_Report
 *            UUrMachineTime_Sixtieths      <- low-res 60-Hz clock
 *            UUrMachineTime_High           <- high-res 64-bit clock
 *            UUrMachineTime_High_Frequency <- ticks-per-second
 *            UUrAtExit_Register
 *            UUrInterruptProc_Install / Deinstall
 *            UUrFOpen
 *            UUrGetSecsSince1900
 *            UUrWindow_GetSize
 *            UUrStack_GetPCChain
 *
 * TIMING:  clock_gettime(CLOCK_MONOTONIC) replaces QueryPerformanceCounter
 *          (Win32) and Microseconds (Mac).  One tick = 1 nanosecond on all
 *          modern Linux kernels, so High_Frequency returns 1,000,000,000.
 *
 * INTERRUPT PROC: implemented with a POSIX pthread so it exactly mirrors the
 *          Win32 CreateThread approach.  The thread sleeps for 1000/N ms
 *          between callbacks, adjusting dynamically (same as Win32).
 *
 * Copyright (c) 2026 Cronocide. MIT License — see COPYRIGHT at the repo root.
 * (Original port file; contains no Bungie-authored code.)
 */

#if UUmPlatform == UUmPlatform_Linux

#include "BFW.h"
#include "BFW_Platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <stdarg.h>
#include <sys/time.h>

/* =========================================================================
 * Internal helpers
 * ========================================================================= */

/* Read CLOCK_MONOTONIC into a 64-bit nanosecond count. */
static UUtInt64 UUiLinux_MonoNs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (UUtInt64)ts.tv_sec * 1000000000LL + (UUtInt64)ts.tv_nsec;
}

/* =========================================================================
 * High-resolution timer
 *
 * UUrMachineTime_High()           -> ticks (nanoseconds)
 * UUrMachineTime_High_Frequency() -> ticks per second (1e9)
 * ========================================================================= */

UUtInt64 UUrMachineTime_High(void)
{
    return UUiLinux_MonoNs();
}

double UUrMachineTime_High_Frequency(void)
{
    return 1000000000.0;   /* 1 tick == 1 nanosecond */
}

/* =========================================================================
 * Low-resolution timer — 60-Hz ticks (same semantics as Win32 / Mac)
 *
 * Win32: (GetTickCount * 3) / 50  →  converts milliseconds to 60ths/sec.
 * Mac:   TickCount()              →  already in 60ths/sec.
 * Linux: nanoseconds / (1e9/60)   →  same result.
 *
 * The returned value wraps after ~2.3 years at 32 bits, matching Win32.
 * ========================================================================= */

UUtUns32 UUrMachineTime_Sixtieths(void)
{
    UUtInt64 ns = UUiLinux_MonoNs();
    /* ns / (1,000,000,000 / 60) = ns * 60 / 1,000,000,000 */
    return (UUtUns32)((ns * 60LL) / 1000000000LL);
}

/* =========================================================================
 * Calendar time — seconds since 1900-01-01 00:00:00
 *
 * time(NULL) gives seconds since Unix epoch (1970-01-01).
 * Add the 70-year offset: 70 * 365.25 * 86400 rounded to whole seconds.
 * ========================================================================= */

#define UUcLinux_1900_to_1970_secs  2208988800UL   /* (70 years in seconds) */

UUtUns32 UUrGetSecsSince1900(void)
{
    time_t t = time(NULL);
    return (UUtUns32)((UUtUns32)t + UUcLinux_1900_to_1970_secs);
}

/* =========================================================================
 * UUrAtExit_Register
 *
 * Win32: just wraps atexit().  We do the same.
 * ========================================================================= */

UUtError UUrAtExit_Register(UUtAtExitProc inAtExitProc)
{
    atexit(inAtExitProc);
    return UUcError_None;
}

/* =========================================================================
 * UUrFOpen — open a file by name, translating path separators.
 *
 * Win32 version: plain fopen (Windows uses \ but Win32 API accepts /).
 * Mac version: translates \ -> : for HFS paths.
 * Linux version: translate \ -> / (game data has Windows-style paths).
 *
 * Also handles the UNC prefix (\\server\share\...) by stripping it the same
 * way the Mac version did.
 * ========================================================================= */

FILE *UUrFOpen(char *name, char *mode)
{
    char   munged[1024];
    char  *src = name;
    char  *dst = munged;
    size_t space = sizeof(munged) - 1;

    if (!name || !mode)
        return NULL;

    /* Strip UNC prefix \\server\share\ */
    if (src[0] == '\\' && src[1] == '\\')
    {
        src += 2;
        /* skip server name */
        while (*src && *src != '\\') src++;
        if (*src == '\\') src++;
        /* skip share name */
        while (*src && *src != '\\') src++;
        if (*src == '\\') src++;
    }

    /* Translate backslashes to forward slashes, collapse ..\\ -> ../ */
    while (*src && space > 0)
    {
        if (*src == '\\')
        {
            *dst++ = '/';
            src++;
            space--;
        }
        else
        {
            *dst++ = *src++;
            space--;
        }
    }
    *dst = '\0';

    return fopen(munged, mode);
}

/* =========================================================================
 * UUrWindow_GetSize
 *
 * The SDL2 platform layer (Oni_Platform_SDL.c) keeps the window as a
 * SDL_Window* stored in a UUtWindow (void*).  To avoid dragging SDL2 headers
 * into this file we call SDL_GetWindowSize via a weak or indirect call.
 * For now this is a conservative fallback: callers that need the real size
 * should query SDL_GetWindowSize directly through the platform layer.
 *
 * Any caller that actually needs dimensions passes the SDL_Window* here;
 * we cast to SDL_Window* and call SDL_GetWindowSize().  Including SDL.h
 * here is safe because the Makefile already has SDL2 in CFLAGS/INCLUDES.
 * ========================================================================= */

#include <SDL2/SDL.h>

void UUrWindow_GetSize(
    UUtWindow  inWindow,
    UUtUns16  *outWidth,
    UUtUns16  *outHeight)
{
    if (inWindow && outWidth && outHeight)
    {
        int w = 0, h = 0;
        SDL_GetWindowSize((SDL_Window *)inWindow, &w, &h);
        *outWidth  = (UUtUns16)w;
        *outHeight = (UUtUns16)h;
    }
    else
    {
        if (outWidth)  *outWidth  = 0;
        if (outHeight) *outHeight = 0;
    }
}

/* =========================================================================
 * Interrupt-proc (periodic callback thread)
 *
 * Mirrors Win32's CreateThread approach: spawn a pthread that calls the
 * callback at the requested frequency, adjusting sleep to compensate for
 * drift (same adaptive-sleep algorithm as Win32).
 *
 * The struct is opaque to callers (declared forward in BFW.h).
 * ========================================================================= */

struct UUtInterruptProcRef
{
    UUtInterruptProc    interruptProc;
    UUtInt32            period_ms;   /* 1000 / triggersPerSec */
    void               *refCon;

    volatile UUtBool    active;
    volatile UUtBool    quit;

    pthread_t           thread;
};

static void *UUiInterruptProc_Thread(void *arg)
{
    UUtInterruptProcRef *ref = (UUtInterruptProcRef *)arg;
    UUtBool  keep_going = UUcTrue;
    long     sleep_ms   = ref->period_ms;

    ref->active = UUcTrue;

    while (keep_going)
    {
        if (!ref->quit)
        {
            struct timespec before, after;
            long elapsed_ms;

            clock_gettime(CLOCK_MONOTONIC, &before);

            keep_going = ref->interruptProc(ref->refCon);

            /* Sleep for the requested period */
            if (sleep_ms > 0)
            {
                struct timespec req;
                req.tv_sec  = sleep_ms / 1000;
                req.tv_nsec = (sleep_ms % 1000) * 1000000L;
                nanosleep(&req, NULL);
            }

            /* Adaptive adjustment (mirrors Win32 version) */
            clock_gettime(CLOCK_MONOTONIC, &after);
            elapsed_ms = (long)(
                ((long long)after.tv_sec * 1000 + after.tv_nsec / 1000000) -
                ((long long)before.tv_sec * 1000 + before.tv_nsec / 1000000));

            if (elapsed_ms < ref->period_ms)
                sleep_ms++;
            else if (elapsed_ms > ref->period_ms)
            {
                sleep_ms--;
                if (sleep_ms < 0) sleep_ms = 0;
            }
        }
        else
        {
            keep_going = UUcFalse;
        }
    }

    ref->active = UUcFalse;
    return NULL;
}

UUtError UUrInterruptProc_Install(
    UUtInterruptProc     interruptProc,
    UUtInt32             triggersPerSec,
    void                *refCon,
    UUtInterruptProcRef **outInterruptProcRef)
{
    UUtInterruptProcRef *ref;
    int rc;

    *outInterruptProcRef = NULL;

    ref = (UUtInterruptProcRef *)UUrMemory_Block_New(sizeof(UUtInterruptProcRef));
    if (ref == NULL)
    {
        UUmError_ReturnOnErrorMsg(UUcError_OutOfMemory,
            "UUrInterruptProc_Install: could not allocate proc ref");
    }

    UUrMemory_Clear(ref, sizeof(UUtInterruptProcRef));

    ref->interruptProc = interruptProc;
    ref->refCon        = refCon;
    ref->period_ms     = (triggersPerSec > 0) ? (1000 / triggersPerSec) : 33;
    ref->quit          = UUcFalse;
    ref->active        = UUcFalse;

    rc = pthread_create(&ref->thread, NULL, UUiInterruptProc_Thread, ref);
    if (rc != 0)
    {
        UUrMemory_Block_Delete(ref);
        UUmError_ReturnOnErrorMsg(UUcError_Generic,
            "UUrInterruptProc_Install: pthread_create failed");
    }

    *outInterruptProcRef = ref;
    return UUcError_None;
}

void UUrInterruptProc_Deinstall(UUtInterruptProcRef *ref)
{
    if (!ref) return;

    ref->quit = UUcTrue;

    /* Wait up to 3 seconds for the thread to exit (matches Win32 timeout). */
    {
        int     i;
        int     timeout_ms = 3000;
        int     step_ms    = 10;

        for (i = 0; i < timeout_ms / step_ms && ref->active; i++)
        {
            struct timespec req = { 0, step_ms * 1000000L };
            nanosleep(&req, NULL);
        }
    }

    pthread_join(ref->thread, NULL);
    UUrMemory_Block_Delete(ref);
}

/* =========================================================================
 * Platform init / terminate / idle / report
 * ========================================================================= */

UUtError UUrPlatform_Initialize(UUtBool initializeBasePlatform)
{
    /*
     * Nothing platform-specific needed at this level.  The SDL2 window and
     * input subsystems are initialised by Oni_Platform_SDL.c before this
     * is called.  Win32 did system-sleep prevention and keyboard-hook
     * installation here; those have no POSIX equivalents worth adding.
     */
    (void)initializeBasePlatform;

    UUrStartupMessage("Linux platform initialized");

    return UUcError_None;
}

void UUrPlatform_Terminate(void)
{
    /* Nothing to tear down; SDL cleanup is handled by Oni_Platform_SDL.c */
    return;
}

/*
 * UUrPlatform_Idle — called from the game loop when idle time is available.
 * Win32: SleepEx(4, FALSE).  We do the same with nanosleep.
 */
void UUrPlatform_Idle(UUtWindow mainWindow, UUtUns32 inIdleTime)
{
    (void)mainWindow;

    if (inIdleTime > 0)
    {
        struct timespec req = { 0, 4 * 1000000L }; /* 4 ms */
        nanosleep(&req, NULL);
    }
}

/*
 * MameAndDestroy — Win32 deletes the exe; Mac zeroes the code resource.
 * On Linux we have no equivalent need; exit(1) is the safe fallback.
 */
void UUrPlatform_MameAndDestroy(void)
{
    exit(1);
}

/* =========================================================================
 * SIMD detection / reporting — ARM NEON is present on armhf ARMv7-A but
 * the game's SIMD paths (3DNow!/AltiVec) are all disabled at compile time
 * (USE_FAST_MATH is not defined).  Report false / do nothing.
 * ========================================================================= */

UUtBool UUrPlatform_SIMD_IsPresent(void)
{
    return UUcFalse;
}

void UUrPlatform_SIMD_Initialize(void)
{
    /* Nothing — SIMD paths are not compiled for ARM. */
}

void UUrPlatform_SIMD_Report(void)
{
    /* COrConsole_Print("SIMD not compiled for ARM"); */
}

void UUrPlatform_Report(void)
{
    UUrPlatform_SIMD_Report();
}

/* =========================================================================
 * Stack trace — not implemented on ARM Linux (no imagehlp equivalent).
 * Return 0 chains to signal "no information".
 * ========================================================================= */

UUtUns32 UUrStack_GetPCChain(
    UUtUns32 *ioChainList,
    UUtUns32  inMaxNumChains)
{
    (void)ioChainList;
    (void)inMaxNumChains;
    return 0;
}

#endif /* UUmPlatform == UUmPlatform_Linux */
