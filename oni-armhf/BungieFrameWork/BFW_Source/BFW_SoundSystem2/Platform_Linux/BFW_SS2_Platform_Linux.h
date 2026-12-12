// ======================================================================
// BFW_SS2_Platform_Linux.h
// ======================================================================
// Linux/SDL2 sound-system-2 platform header.
//
// SStGuard is a recursive pthread mutex (Win32 CRITICAL_SECTION semantics).
// SStSoundChannel_PlatformData holds the pull-model mixer state: the SDL
// audio callback decodes source blocks (MS-ADPCM / PCM16 / legacy IMA4) on
// demand into a small per-channel PCM buffer and resamples from it with a
// 16.16 fixed-point cursor. There is no ring buffer and no refill thread.
#pragma once

#ifndef BFW_SS2_PLATFORM_LINUX_H
#define BFW_SS2_PLATFORM_LINUX_H

// ======================================================================
// includes
// ======================================================================
#include "BFW.h"
#include <pthread.h>

// ======================================================================
// defines
// ======================================================================
// kept for the platform-neutral code that sizes arrays off it
#define	SScNotifiesPerChannel		3

// source coding formats (parsed from the SNDD WAVE header / engine flags)
enum
{
	SScLinuxCodec_None		= 0,
	SScLinuxCodec_PCM16		= 1,	// 16-bit little-endian PCM
	SScLinuxCodec_MSADPCM	= 2,	// Microsoft ADPCM (retail PC data)
	SScLinuxCodec_IMA4		= 3		// Apple/engine IMA 4:1 (Mac demo data)
};

// ======================================================================
// typedefs
// ======================================================================
// Thread guard == recursive mutex; helpers implemented in the platform .c.
typedef pthread_mutex_t				SStGuard;

typedef struct SStSoundChannel_PlatformData
{
	// ---- source format (parsed in SS2rPlatform_SoundChannel_SetSoundData)
	UUtUns16					codec;				// SScLinuxCodec_*
	UUtUns16					src_channels;		// 1 or 2
	UUtUns32					src_rate;			// samples per second
	UUtUns32					block_align;		// bytes per coded block
	UUtUns32					samples_per_block;	// frames per coded block

	// ---- source cursor
	UUtUns32					src_offset;			// bytes consumed from sound_data->data
	UUtUns32					ima_packet;			// legacy IMA: packets consumed

	// ---- decoded PCM block (interleaved Sint16, src_channels wide)
	UUtInt16					*pcm;				// capacity = pcm_capacity frames
	UUtUns32					pcm_frames;			// valid frames currently decoded
	UUtUns32					pcm_capacity;		// allocated frames

	// ---- resample cursor into pcm, 16.16 fixed-point frames
	UUtUns32					pcm_pos_fx;

	// ---- mixer parameters (owned by this backend)
	float						mix_volume;			// final scalar from SetVolume
	float						mix_pan_left;
	float						mix_pan_right;

	UUtBool						ended;				// source exhausted (non-looping)

	// ---- cross-thread service request. The SDL audio thread must NEVER
	// call engine functions (SSrGroup_Play etc. mutate shared ambient/
	// channel state — that races the main thread setting up a fresh
	// ambient, which intermittently silenced level-start music/dialog).
	// The callback only sets svc_pending; the main-thread service point
	// (SS2rPlatform_PerformanceStartFrame, run from SS2rUpdate) does the
	// engine work, mirroring the Win32 refill thread.
	volatile UUtBool			svc_pending;		// reached end-of-source this pass

} SStSoundChannel_PlatformData;

// ======================================================================
#endif /* BFW_SS2_PLATFORM_LINUX_H */
