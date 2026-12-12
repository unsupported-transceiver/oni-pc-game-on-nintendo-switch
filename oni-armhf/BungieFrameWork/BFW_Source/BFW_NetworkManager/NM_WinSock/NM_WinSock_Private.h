// ======================================================================
// NM_WS_UDP_Private.h
// ======================================================================
#ifndef NM_WS_UDP_PRIVATE_H
#define NM_WS_UDP_PRIVATE_H

// ======================================================================
// includes
// ======================================================================
#if (UUmPlatform == UUmPlatform_Win32)
#include <WinSock2.h>
#endif
#include "NM_Queues.h"

// ======================================================================
// typedef
// ======================================================================
#if (UUmPlatform == UUmPlatform_Win32)
struct NMtNetContextPrivate
{
	SOCKET				socket;
	WSAEVENT			event;
	NMtQueues			queues;

};
#else
/* Linux/ARM: NMtNetContextPrivate is referenced by NMtNetContext but
   NMrNetContext_New/Delete never reach network code on this platform.
   Provide an empty placeholder so the forward declaration in
   BFW_NetworkManager.h compiles. */
struct NMtNetContextPrivate
{
	int					_unused;
};
#endif

// ======================================================================
#endif /* NM_WS_UDP_PRIVATE_H */