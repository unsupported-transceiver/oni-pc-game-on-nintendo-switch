// ======================================================================
// BFW_SS2_Platform_Linux.c
// ======================================================================
// Linux/SDL2 implementation of the SoundSystem2 platform layer.
//
// Architecture (pull model — no ring buffer, no refill thread):
//  - SS2rPlatform_Initialize opens an SDL2 audio device (22050 Hz stereo
//    S16), after making sure the SDL audio subsystem is initialized (the
//    video platform layer does NOT init audio).
//  - SS2rPlatform_SoundChannel_SetSoundData parses the sound's format:
//    retail PC SNDD instances carry a 50-byte WAVE fmt header (flag 0x8) —
//    wFormatTag 2 = MS-ADPCM (nearly all AE sounds), 1 = PCM16. Data
//    without the header (Mac demo) uses the engine flags: Compressed =
//    IMA4 via the engine codec, else raw PCM16.
//  - The SDL callback mixes every playing channel: it decodes coded blocks
//    on demand into a small per-channel PCM buffer and steps through it
//    with a 16.16 fixed-point cursor (handles 44100->22050 content and
//    pitch), applying volume + stereo pan, with saturating adds.
//  - End of a non-looping sound: the channel is marked not-playing, same
//    as the Win32 refill thread did via SoundChannel_Stop.
//
// Guards are recursive pthread mutexes (Win32 CRITICAL_SECTION semantics).
// The DSr* DebuggerSymbols stubs live here as well (as on Win32 shipping).
// ======================================================================

// ======================================================================
// includes
// ======================================================================
#include "bfw_math.h"

#include "BFW.h"
#include "BFW_SoundSystem2.h"
#include "BFW_SS2_Private.h"
#include "BFW_SS2_Platform.h"
#include "BFW_SS2_IMA.h"
#include "BFW_DebuggerSymbols.h"

#include <SDL2/SDL.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

// ======================================================================
// defines
// ======================================================================
#define SScMaxSoundChannels		16

// device output format
#define SScOutRate				22050
#define SScOutChannels			2
#define SScSDLBufferFrames		1024	/* ~46 ms latency at 22050 Hz */

// retail SNDD flag: a 50-byte WAVE fmt header is present in format_header
#define SScRetailFlag_HasWaveHeader	0x0008

// WAVE format tags
#define SScWaveTag_PCM			0x0001
#define SScWaveTag_MSADPCM		0x0002

// ======================================================================
// globals
// ======================================================================
static SDL_AudioDeviceID	SSgAudioDevice = 0;

static SStSoundChannel		*SSgChannelArray[SScMaxSoundChannels];
static UUtUns32				SSgNumActiveChannels = 0;

// ======================================================================
// WAVE fmt header parsing
// ======================================================================
static UUtUns16 SSiRead16(const UUtUns8 *p) { return (UUtUns16)(p[0] | (p[1] << 8)); }
static UUtUns32 SSiRead32(const UUtUns8 *p) {
	return (UUtUns32)(p[0] | (p[1] << 8) | ((UUtUns32)p[2] << 16) | ((UUtUns32)p[3] << 24));
}

// Parse the channel's source format from the sound data. Returns UUcFalse
// if the sound cannot be played.
static UUtBool
SSiChannel_ParseFormat(
	SStSoundChannel		*ioChannel,
	SStSoundData		*inSoundData)
{
	SStSoundChannel_PlatformData	*pd = &ioChannel->pd;

	pd->codec             = SScLinuxCodec_None;
	pd->src_channels      = 1;
	pd->src_rate          = 22050;
	pd->block_align       = 0;
	pd->samples_per_block = 0;

	if (inSoundData->flags & SScRetailFlag_HasWaveHeader)
	{
		const UUtUns8	*fmt   = (const UUtUns8*)inSoundData->format_header;
		UUtUns16		 wTag  = SSiRead16(fmt + 0);
		UUtUns16		 nCh   = SSiRead16(fmt + 2);
		UUtUns32		 rate  = SSiRead32(fmt + 4);
		UUtUns16		 align = SSiRead16(fmt + 12);
		UUtUns16		 bits  = SSiRead16(fmt + 14);

		if (nCh != 1 && nCh != 2)      { return UUcFalse; }
		if (rate < 4000 || rate > 96000) { return UUcFalse; }

		pd->src_channels = nCh;
		pd->src_rate     = rate;

		if (wTag == SScWaveTag_MSADPCM && bits == 4 && align >= 7u * nCh)
		{
			pd->codec             = SScLinuxCodec_MSADPCM;
			pd->block_align       = align;
			// frames per block: 2 header samples + 2 samples per data byte (per channel)
			pd->samples_per_block = ((align - 7u * nCh) * 2u) / nCh + 2u;
		}
		else if (wTag == SScWaveTag_PCM && bits == 16)
		{
			pd->codec             = SScLinuxCodec_PCM16;
			pd->block_align       = 2u * nCh;
			pd->samples_per_block = 1024;	/* decode granularity, arbitrary */
		}
		else
		{
			return UUcFalse;
		}
	}
	else
	{
		// Mac demo data: engine flags describe the format
		pd->src_channels = (inSoundData->flags & SScSoundDataFlag_Stereo) ? 2 : 1;
		pd->src_rate     = 22050;

		if (inSoundData->flags & SScSoundDataFlag_Compressed)
		{
			pd->codec             = SScLinuxCodec_IMA4;
			pd->block_align       = 0;	/* engine codec tracks packets itself */
			pd->samples_per_block = SScIMA_SamplesPerPacket * 8;	/* decode 8 packets per refill */
		}
		else
		{
			pd->codec             = SScLinuxCodec_PCM16;
			pd->block_align       = 2u * pd->src_channels;
			pd->samples_per_block = 1024;
		}
	}

	return UUcTrue;
}

// ======================================================================
// MS-ADPCM block decoder (standard coefficient table)
// ======================================================================
static const UUtInt32 SSgMSAdaptTable[16] = {
	230, 230, 230, 230, 307, 409, 512, 614,
	768, 614, 512, 409, 307, 230, 230, 230
};
static const UUtInt32 SSgMSCoef1[7] = { 256, 512, 0, 192, 240, 460, 392 };
static const UUtInt32 SSgMSCoef2[7] = { 0, -256, 0, 64, 0, -208, -232 };

static UUcInline UUtInt16
SSiClamp16(UUtInt32 v)
{
	if (v >  32767) { return  32767; }
	if (v < -32768) { return -32768; }
	return (UUtInt16)v;
}

// Decode one MS-ADPCM nibble given the per-channel decoder state.
static UUcInline UUtInt16
SSiMSADPCM_Nibble(
	UUtInt32	*ioSamp1,
	UUtInt32	*ioSamp2,
	UUtInt32	*ioDelta,
	UUtInt32	 inCoef1,
	UUtInt32	 inCoef2,
	UUtUns8		 inNibble)
{
	UUtInt32	signed_nibble = (inNibble & 0x8) ? ((UUtInt32)inNibble - 16) : (UUtInt32)inNibble;
	UUtInt32	predictor;

	predictor = ((*ioSamp1 * inCoef1) + (*ioSamp2 * inCoef2)) >> 8;
	predictor += signed_nibble * (*ioDelta);
	predictor = (predictor > 32767) ? 32767 : ((predictor < -32768) ? -32768 : predictor);

	*ioSamp2 = *ioSamp1;
	*ioSamp1 = predictor;

	*ioDelta = (SSgMSAdaptTable[inNibble] * (*ioDelta)) >> 8;
	if (*ioDelta < 16) { *ioDelta = 16; }

	return (UUtInt16)predictor;
}

// Decode one full MS-ADPCM block into interleaved Sint16.
// Returns the number of frames decoded (0 on malformed input).
static UUtUns32
SSiMSADPCM_DecodeBlock(
	const UUtUns8	*inBlock,
	UUtUns32		 inBlockBytes,
	UUtUns32		 inChannels,
	UUtInt16		*outPCM,
	UUtUns32		 inMaxFrames)
{
	UUtInt32	pred[2], delta[2], samp1[2], samp2[2];
	UUtInt32	c1[2], c2[2];
	UUtUns32	ch, frames, header_bytes;
	const UUtUns8	*p = inBlock;

	header_bytes = 7u * inChannels;
	if (inBlockBytes < header_bytes) { return 0; }

	for (ch = 0; ch < inChannels; ch++)
	{
		pred[ch] = p[ch];
		if (pred[ch] > 6) { pred[ch] = 6; }
		c1[ch] = SSgMSCoef1[pred[ch]];
		c2[ch] = SSgMSCoef2[pred[ch]];
	}
	p += inChannels;
	for (ch = 0; ch < inChannels; ch++) {
		delta[ch] = (UUtInt16)SSiRead16(p); p += 2;
	}
	for (ch = 0; ch < inChannels; ch++) {
		samp1[ch] = (UUtInt16)SSiRead16(p); p += 2;
	}
	for (ch = 0; ch < inChannels; ch++) {
		samp2[ch] = (UUtInt16)SSiRead16(p); p += 2;
	}

	// the two seed samples are emitted first, oldest first
	frames = 0;
	if (frames < inMaxFrames) {
		for (ch = 0; ch < inChannels; ch++) { outPCM[frames * inChannels + ch] = SSiClamp16(samp2[ch]); }
		frames++;
	}
	if (frames < inMaxFrames) {
		for (ch = 0; ch < inChannels; ch++) { outPCM[frames * inChannels + ch] = SSiClamp16(samp1[ch]); }
		frames++;
	}

	// nibble data: high nibble first; channels alternate per nibble when stereo
	{
		const UUtUns8	*data     = inBlock + header_bytes;
		UUtUns32		 data_len = inBlockBytes - header_bytes;
		UUtUns32		 i;

		if (inChannels == 1)
		{
			for (i = 0; i < data_len && frames + 1 < inMaxFrames + 1; i++)
			{
				UUtUns8 byte = data[i];
				if (frames < inMaxFrames) {
					outPCM[frames++] = SSiMSADPCM_Nibble(&samp1[0], &samp2[0], &delta[0], c1[0], c2[0], (UUtUns8)(byte >> 4));
				}
				if (frames < inMaxFrames) {
					outPCM[frames++] = SSiMSADPCM_Nibble(&samp1[0], &samp2[0], &delta[0], c1[0], c2[0], (UUtUns8)(byte & 0xF));
				}
			}
		}
		else
		{
			// stereo: high nibble = left, low nibble = right, one frame per byte
			for (i = 0; i < data_len && frames < inMaxFrames; i++)
			{
				UUtUns8 byte = data[i];
				outPCM[frames * 2 + 0] = SSiMSADPCM_Nibble(&samp1[0], &samp2[0], &delta[0], c1[0], c2[0], (UUtUns8)(byte >> 4));
				outPCM[frames * 2 + 1] = SSiMSADPCM_Nibble(&samp1[1], &samp2[1], &delta[1], c1[1], c2[1], (UUtUns8)(byte & 0xF));
				frames++;
			}
		}
	}

	return frames;
}

// ======================================================================
// per-channel block decoding (all codecs)
// ======================================================================
// Decode the next coded block into pd->pcm. Returns UUcFalse when the
// source is exhausted (caller handles looping).
static UUtBool
SSiChannel_DecodeNextBlock(
	SStSoundChannel		*ioChannel)
{
	SStSoundChannel_PlatformData	*pd   = &ioChannel->pd;
	SStSoundData					*sd   = ioChannel->sound_data;
	const UUtUns8					*src;
	UUtUns32						 remain;

	pd->pcm_frames = 0;
	pd->pcm_pos_fx = 0;

	if (sd == NULL || sd->data == NULL || pd->pcm == NULL) { return UUcFalse; }

	src    = (const UUtUns8*)sd->data;
	remain = (sd->num_bytes > pd->src_offset) ? (sd->num_bytes - pd->src_offset) : 0;

	switch (pd->codec)
	{
		case SScLinuxCodec_MSADPCM:
		{
			UUtUns32 block = (remain < pd->block_align) ? remain : pd->block_align;
			if (block <= 7u * pd->src_channels) { return UUcFalse; }

			pd->pcm_frames = SSiMSADPCM_DecodeBlock(
				src + pd->src_offset, block, pd->src_channels,
				pd->pcm, pd->pcm_capacity);
			pd->src_offset += block;
			return (pd->pcm_frames > 0);
		}

		case SScLinuxCodec_PCM16:
		{
			UUtUns32 frame_bytes = 2u * pd->src_channels;
			UUtUns32 want_bytes  = pd->pcm_capacity * frame_bytes;
			UUtUns32 take        = (remain < want_bytes) ? remain : want_bytes;

			take -= take % frame_bytes;
			if (take == 0) { return UUcFalse; }

			memcpy(pd->pcm, src + pd->src_offset, take);
			pd->src_offset += take;
			pd->pcm_frames  = take / frame_bytes;
			return UUcTrue;
		}

		case SScLinuxCodec_IMA4:
		{
			// engine codec: packets of SScIMA_SamplesPerPacket frames
			UUtUns32 want_packets = pd->pcm_capacity / SScIMA_SamplesPerPacket;
			UUtUns32 done;

			if (want_packets == 0) { want_packets = 1; }

			done = SSrIMA_DecompressSoundData(
				ioChannel->sound_data,
				(UUtUns8*)pd->pcm,
				want_packets,
				pd->ima_packet);
			if (done == 0) { return UUcFalse; }

			pd->ima_packet += done;
			pd->pcm_frames  = done * SScIMA_SamplesPerPacket;
			return UUcTrue;
		}

		default:
			return UUcFalse;
	}
}

// ======================================================================
// SDL audio callback — mixes all playing channels
// ======================================================================
static void
SSiLinux_AudioCallback(
	void	*userdata,
	Uint8	*stream,
	int		 len)
{
	int			out_frames = len / (int)(sizeof(UUtInt16) * SScOutChannels);
	UUtInt16	*out       = (UUtInt16*)stream;
	UUtUns32	 ci;

	(void)userdata;

	memset(stream, 0, (size_t)len);

	if (SSgGuardAll == NULL) { return; }
	SSrWaitGuard(SSgGuardAll);

	for (ci = 0; ci < SSgNumActiveChannels; ci++)
	{
		SStSoundChannel					*ch = SSgChannelArray[ci];
		SStSoundChannel_PlatformData	*pd;
		UUtUns32						 step_fx;
		float							 vol, pan_l, pan_r;
		int								 f;

		if (ch == NULL)                          { continue; }
		if (!SSiSoundChannel_IsPlaying(ch))      { continue; }
		if (SSiSoundChannel_IsPaused(ch))        { continue; }

		pd = &ch->pd;
		if (pd->codec == SScLinuxCodec_None || pd->pcm == NULL) { continue; }
		if (pd->ended)                           { continue; }

		// resample step: src frames per output frame, 16.16 fixed point
		{
			float pitch = (ch->pitch > 0.01f && ch->pitch < 100.0f) ? ch->pitch : 1.0f;
			float step  = ((float)pd->src_rate * pitch) / (float)SScOutRate;
			step_fx = (UUtUns32)(step * 65536.0f);
			if (step_fx == 0) { step_fx = 1; }
		}

		vol   = pd->mix_volume;
		pan_l = pd->mix_pan_left;
		pan_r = pd->mix_pan_right;
		if (vol < 0.0f)   { vol = 0.0f; }   if (vol > 1.0f)   { vol = 1.0f; }
		if (pan_l < 0.0f) { pan_l = 0.0f; } if (pan_l > 1.0f) { pan_l = 1.0f; }
		if (pan_r < 0.0f) { pan_r = 0.0f; } if (pan_r > 1.0f) { pan_r = 1.0f; }

		for (f = 0; f < out_frames; f++)
		{
			UUtUns32	idx;
			UUtInt32	l_in, r_in, mixed;

			// need more decoded data?
			while ((pd->pcm_pos_fx >> 16) >= pd->pcm_frames)
			{
				pd->pcm_pos_fx -= (pd->pcm_frames << 16);

				if (!SSiChannel_DecodeNextBlock(ch))
				{
					if (SSiSoundChannel_IsLooping(ch) && ch->sound_data != NULL)
					{
						// loop the SAME source data seamlessly right now (no
						// engine call from this thread); ask the main thread to
						// advance to the next group permutation (svc_pending).
						pd->src_offset = 0;
						pd->ima_packet = 0;
						pd->svc_pending = UUcTrue;
						if (!SSiChannel_DecodeNextBlock(ch))
						{
							pd->ended = UUcTrue;
							break;
						}
					}
					else
					{
						// one-shot ended: stop mixing, ask the main thread to
						// advance this ambient's state machine (svc_pending).
						pd->ended = UUcTrue;
						pd->svc_pending = UUcTrue;
						break;
					}
				}
			}
			if (pd->ended) { break; }

			idx = pd->pcm_pos_fx >> 16;
			if (pd->src_channels == 2)
			{
				l_in = pd->pcm[idx * 2 + 0];
				r_in = pd->pcm[idx * 2 + 1];
			}
			else
			{
				l_in = r_in = pd->pcm[idx];
			}

			mixed = (UUtInt32)out[f * 2 + 0] + (UUtInt32)(l_in * vol * pan_l);
			out[f * 2 + 0] = SSiClamp16(mixed);
			mixed = (UUtInt32)out[f * 2 + 1] + (UUtInt32)(r_in * vol * pan_r);
			out[f * 2 + 1] = SSiClamp16(mixed);

			pd->pcm_pos_fx += step_fx;
		}

		// one-shot finished: release the channel like the Win32 backend did
		if (pd->ended)
		{
			SSiSoundChannel_SetPlaying(ch, UUcFalse);
		}
	}

	SSrReleaseGuard(SSgGuardAll);
}

// ======================================================================
// channel list management
// ======================================================================
static void
SSiLinux_ChannelList_Add(
	SStSoundChannel	*inChannel)
{
	UUtUns32 i;
	for (i = 0; i < SScMaxSoundChannels; i++)
	{
		if (SSgChannelArray[i] == NULL)
		{
			SSgChannelArray[i] = inChannel;
			if (i >= SSgNumActiveChannels) { SSgNumActiveChannels = i + 1; }
			return;
		}
	}
}

static void
SSiLinux_ChannelList_Remove(
	SStSoundChannel	*inChannel)
{
	UUtUns32 i;
	for (i = 0; i < SSgNumActiveChannels; i++)
	{
		if (SSgChannelArray[i] == inChannel)
		{
			SSgChannelArray[i] = NULL;
			break;
		}
	}
	while (SSgNumActiveChannels > 0 &&
	       SSgChannelArray[SSgNumActiveChannels - 1] == NULL)
	{
		SSgNumActiveChannels--;
	}
}

// ======================================================================
// Public API — SS2rPlatform_* channel functions
// ======================================================================

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_Initialize(
	SStSoundChannel	*inSoundChannel)
{
	SStSoundChannel_PlatformData	*pd;

	UUmAssert(inSoundChannel);
	pd = &inSoundChannel->pd;

	memset(pd, 0, sizeof(*pd));

	// PCM block buffer: large enough for the biggest MS-ADPCM block the
	// data ships (1024-byte stereo blocks = 1017 frames) and for the other
	// codecs' decode granularity.
	pd->pcm_capacity = 2048;
	pd->pcm = (UUtInt16*)malloc(pd->pcm_capacity * 2u * sizeof(UUtInt16));
	if (pd->pcm != NULL)
	{
		memset(pd->pcm, 0, pd->pcm_capacity * 2u * sizeof(UUtInt16));
	}

	pd->mix_volume    = 1.0f;
	pd->mix_pan_left  = 1.0f;
	pd->mix_pan_right = 1.0f;
	pd->ended         = UUcTrue;	/* nothing to play yet */

	SSiLinux_ChannelList_Add(inSoundChannel);
}

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_Pause(
	SStSoundChannel	*inSoundChannel)
{
	UUmAssert(inSoundChannel);
	if (!SSiSoundChannel_IsPlaying(inSoundChannel)) { return; }
	SSiSoundChannel_SetPaused(inSoundChannel, UUcTrue);
}

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_Play(
	SStSoundChannel	*inSoundChannel)
{
	UUmAssert(inSoundChannel);
	SSiSoundChannel_SetPlaying(inSoundChannel, UUcTrue);
}

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_Resume(
	SStSoundChannel	*inSoundChannel)
{
	UUmAssert(inSoundChannel);
	if (!SSiSoundChannel_IsPlaying(inSoundChannel) ||
	    !SSiSoundChannel_IsPaused(inSoundChannel))
	{
		return;
	}
	SSiSoundChannel_SetPaused(inSoundChannel, UUcFalse);
}

// ----------------------------------------------------------------------
UUtBool
SS2rPlatform_SoundChannel_SetSoundData(
	SStSoundChannel	*inSoundChannel,
	SStSoundData	*inSoundData)
{
	SStSoundChannel_PlatformData	*pd;

	UUmAssert(inSoundChannel);
	UUmAssert(inSoundData);

	pd = &inSoundChannel->pd;

	SSrWaitGuard(SSgGuardAll);

	inSoundChannel->sound_data = inSoundData;

	pd->src_offset = 0;
	pd->ima_packet = 0;
	pd->pcm_frames = 0;
	pd->pcm_pos_fx = 0;
	pd->ended      = UUcFalse;

	if (!SSiChannel_ParseFormat(inSoundChannel, inSoundData))
	{
		static int badfmt = 0;
		if (badfmt < 8)
		{
			badfmt++;
			fprintf(stderr, "[snd] unsupported format: flags=%#x tag=%u\n",
				(unsigned)inSoundData->flags,
				(unsigned)SSiRead16((const UUtUns8*)inSoundData->format_header));
		}
		pd->ended = UUcTrue;
		SSrReleaseGuard(SSgGuardAll);
		return UUcFalse;
	}

	{
		static int sndlog = 0;
		if (sndlog < 12)
		{
			sndlog++;
			fprintf(stderr, "[snd] play codec=%u ch=%u rate=%u align=%u bytes=%u\n",
				pd->codec, pd->src_channels, (unsigned)pd->src_rate,
				(unsigned)pd->block_align, (unsigned)inSoundData->num_bytes);
		}
	}

	SSrReleaseGuard(SSgGuardAll);
	return UUcTrue;
}

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_SetPan(
	SStSoundChannel	*inSoundChannel,
	UUtUns32		 inPanFlags,
	float			 inPan)
{
	SStSoundChannel_PlatformData	*pd;

	UUmAssert(inSoundChannel);
	pd = &inSoundChannel->pd;

	switch (inPanFlags)
	{
		case SScPanFlag_Left:
			pd->mix_pan_left  = 1.0f;
			pd->mix_pan_right = 1.0f - inPan;
			break;

		case SScPanFlag_Right:
			pd->mix_pan_left  = 1.0f - inPan;
			pd->mix_pan_right = 1.0f;
			break;

		case SScPanFlag_None:
		default:
			pd->mix_pan_left  = 1.0f;
			pd->mix_pan_right = 1.0f;
			break;
	}

	// keep the engine's debug fields coherent
	inSoundChannel->pan_left  = pd->mix_pan_left;
	inSoundChannel->pan_right = pd->mix_pan_right;
}

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_SetPitch(
	SStSoundChannel	*inSoundChannel,
	float			 inPitch)
{
	// the mixer reads inSoundChannel->pitch directly each callback
	(void)inSoundChannel;
	(void)inPitch;
}

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_SetVolume(
	SStSoundChannel	*inSoundChannel,
	float			 inVolume)
{
	UUmAssert(inSoundChannel);
	if (inVolume < 0.0f) { inVolume = 0.0f; }
	if (inVolume > 1.0f) { inVolume = 1.0f; }
	inSoundChannel->pd.mix_volume = inVolume;
}

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_Silence(
	SStSoundChannel	*inSoundChannel)
{
	UUmAssert(inSoundChannel);
	inSoundChannel->pd.pcm_frames = 0;
	inSoundChannel->pd.pcm_pos_fx = 0;
}

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_Stop(
	SStSoundChannel	*inSoundChannel)
{
	SStSoundChannel_PlatformData	*pd;

	UUmAssert(inSoundChannel);
	pd = &inSoundChannel->pd;

	SSiSoundChannel_SetPlaying(inSoundChannel, UUcFalse);

	pd->src_offset = 0;
	pd->ima_packet = 0;
	pd->pcm_frames = 0;
	pd->pcm_pos_fx = 0;
	pd->ended      = UUcTrue;
	// Clear any pending main-thread service. Without this a channel stopped
	// by SSrStopAll (e.g. on level transition) still had svc_pending set, so
	// the next PerformanceStartFrame would SSrGroup_Play it back to life —
	// resurrecting the old level's music and re-occupying the channel, which
	// starved the new level's intro ambients (they got RESERVE FAILED and
	// played silently). A stopped channel must never be serviced.
	pd->svc_pending = UUcFalse;
}

// ----------------------------------------------------------------------
void
SS2rPlatform_SoundChannel_Terminate(
	SStSoundChannel	*inSoundChannel)
{
	UUmAssert(inSoundChannel);

	SSiSoundChannel_SetPlaying(inSoundChannel, UUcFalse);

	SSrWaitGuard(SSgGuardAll);
	if (inSoundChannel->pd.pcm != NULL)
	{
		free(inSoundChannel->pd.pcm);
		inSoundChannel->pd.pcm = NULL;
	}
	SSiLinux_ChannelList_Remove(inSoundChannel);
	SSrReleaseGuard(SSgGuardAll);
}

// ======================================================================
// SS2rPlatform_Initialize / Terminate / thread hooks
// ======================================================================

// ----------------------------------------------------------------------
UUtError
SS2rPlatform_Initialize(
	UUtWindow	 inWindow,
	UUtUns32	*outNumChannels,
	UUtBool		 inUseSound)
{
	SDL_AudioSpec	desired;
	SDL_AudioSpec	obtained;
	UUtUns32		i;

	(void)inWindow;

	for (i = 0; i < SScMaxSoundChannels; i++) { SSgChannelArray[i] = NULL; }
	SSgNumActiveChannels = 0;
	SSgAudioDevice       = 0;

	*outNumChannels = SScMaxSoundChannels;

	if (!inUseSound) { return UUcError_None; }

	// the video platform layer inits VIDEO|EVENTS|GAMECONTROLLER only
	if (SDL_WasInit(SDL_INIT_AUDIO) == 0)
	{
		if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
		{
			fprintf(stderr, "[snd] SDL audio init failed: %s\n", SDL_GetError());
			return UUcError_None;	/* run silent */
		}
	}

	memset(&desired, 0, sizeof(desired));
	desired.freq     = SScOutRate;
	desired.format   = AUDIO_S16LSB;
	desired.channels = SScOutChannels;
	desired.samples  = SScSDLBufferFrames;
	desired.callback = SSiLinux_AudioCallback;

	SSgAudioDevice = SDL_OpenAudioDevice(NULL, 0, &desired, &obtained, 0);
	if (SSgAudioDevice == 0)
	{
		fprintf(stderr, "[snd] SDL_OpenAudioDevice failed: %s (driver=%s)\n",
			SDL_GetError(), SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "none");
		return UUcError_None;	/* run silent */
	}

	fprintf(stderr, "[snd] audio device open: %d Hz %d ch (driver=%s)\n",
		obtained.freq, obtained.channels, SDL_GetCurrentAudioDriver());

	return UUcError_None;
}

// ----------------------------------------------------------------------
UUtError
SS2rPlatform_InitializeThread(
	void)
{
	// pull-model: SDL's audio thread does all the work
	if (SSgAudioDevice != 0)
	{
		SDL_PauseAudioDevice(SSgAudioDevice, 0);
	}
	return UUcError_None;
}

// ----------------------------------------------------------------------
void
SS2rPlatform_TerminateThread(
	void)
{
}

// ----------------------------------------------------------------------
void
SS2rPlatform_Terminate(
	void)
{
	if (SSgAudioDevice != 0)
	{
		SDL_PauseAudioDevice(SSgAudioDevice, 1);
		SDL_CloseAudioDevice(SSgAudioDevice);
		SSgAudioDevice = 0;
	}
	SSgNumActiveChannels = 0;
}

// ======================================================================
// Debug / performance stubs
// ======================================================================

void
SS2rPlatform_GetDebugNeeds(
	UUtUns32	*outNumLines)
{
	*outNumLines = 0;
}

void
SS2rPlatform_ShowDebugInfo_Overall(
	IMtPoint2D	*inDest)
{
	(void)inDest;
}

// Main-thread channel service. Called from SS2rUpdate (via
// PerformanceStartFrame) BEFORE the ambient state machine runs each frame.
// The audio callback flags channels that reached end-of-source; here — on
// the main thread, where touching engine state is safe — we do the Win32
// refill-thread work: advance looping channels to the next group
// permutation, and advance one-shot ambients' state machines.
void
SS2rPlatform_PerformanceStartFrame(
	void)
{
	UUtUns32 i;

	if (SSgGuardAll == NULL) { return; }

	SSrWaitGuard(SSgGuardAll);

	for (i = 0; i < SSgNumActiveChannels; i++)
	{
		SStSoundChannel	*ch = SSgChannelArray[i];

		if (ch == NULL)              { continue; }
		if (!ch->pd.svc_pending)     { continue; }
		ch->pd.svc_pending = UUcFalse;

		// never service a channel that has been stopped/freed — re-rolling
		// it would resurrect a dead sound and steal the channel back from
		// whoever reserved it next.
		if (!SSiSoundChannel_IsPlaying(ch)) { continue; }

		if (SSiSoundChannel_IsLooping(ch) && ch->group != NULL)
		{
			// advance to the next permutation of the group (layered music
			// progression). SSrGroup_Play → SetSoundData resets our cursors.
			SSrGroup_Play(ch->group, ch, "sound channel", NULL);
		}
		else if (SSiSoundChannel_IsAmbient(ch))
		{
			// one-shot ambient finished: advance its state machine, exactly
			// as the Win32 buffer-completion path did.
			SSiSoundChannel_SetUpdating(ch, UUcTrue);
			SSiPlayingAmbient_UpdateSoundChannel(ch);
			SSiSoundChannel_SetUpdating(ch, UUcFalse);
		}
	}

	SSrReleaseGuard(SSgGuardAll);
}

void
SS2rPlatform_PerformanceEndFrame(
	void)
{
}

// ======================================================================
// Guards — recursive pthread mutexes (Win32 CRITICAL_SECTION semantics)
// ======================================================================

void
SSrCreateGuard(
	SStGuard	**inGuard)
{
	SStGuard				*guard;
	pthread_mutexattr_t		 attr;

	guard = (SStGuard*)malloc(sizeof(SStGuard));
	if (guard == NULL) { *inGuard = NULL; return; }

	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(guard, &attr);
	pthread_mutexattr_destroy(&attr);

	*inGuard = guard;
}

void
SSrDeleteGuard(
	SStGuard	*inGuard)
{
	if (inGuard == NULL) { return; }
	pthread_mutex_destroy(inGuard);
	free(inGuard);
}

void
SSrWaitGuard(
	SStGuard	*inGuard)
{
	if (inGuard == NULL) { return; }
	pthread_mutex_lock(inGuard);
}

void
SSrReleaseGuard(
	SStGuard	*inGuard)
{
	if (inGuard == NULL) { return; }
	pthread_mutex_unlock(inGuard);
}

// ======================================================================
// DSr* — DebuggerSymbols stubs (no .xSYM on Linux, same as Win32 shipping)
// ======================================================================

UUtError
DSrInitialize(
	void)
{
	return UUcError_None;
}

void
DSrTerminate(
	void)
{
}

UUtError
DSrProgramCounter_GetFileAndLine(
	UUtUns32	 inProgramCounter,
	char		*outFile,
	char		*outFunctionName,
	UUtUns32	*outLine)
{
	(void)inProgramCounter;
	if (outFile)         { outFile[0]         = '\0'; }
	if (outFunctionName) { outFunctionName[0] = '\0'; }
	if (outLine)         { *outLine           = 0;    }
	return UUcError_Generic;
}
