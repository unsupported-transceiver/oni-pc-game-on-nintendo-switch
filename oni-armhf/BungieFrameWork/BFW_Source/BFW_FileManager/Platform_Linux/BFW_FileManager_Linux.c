/*
	FILE:	BFW_FileManager_Linux.c

	PURPOSE: POSIX/Linux FileManager backend for the Oni port.
	         Mirrors BFW_FileManager_Win32.c in interface; uses stdio/POSIX
	         (open/stat/opendir/readdir/mmap) instead of Win32 API.

	CASE-INSENSITIVITY NOTE:
	  Linux filesystems are case-sensitive; Oni's shipped data was authored on
	  Windows/Mac (case-insensitive). BFiFind_CaseInsensitive() does an
	  opendir scan to locate a file whose name matches case-insensitively when
	  an exact-case open fails. This affects BFrFile_Open, BFrFileRef_FileExists,
	  BFrFileRef_IsDirectory, BFrFileRef_IsLocked, and BFrDirectory_* iteration.

	ASYNC NOTE:
	  Async read/write functions are synchronous stubs. The Mac impl also stubs
	  these with UUmAssert(0); we do the same.

	FILE MAPPING:
	  BFrFile_Map tries mmap(MAP_PRIVATE) first (fast, zero-copy) then falls back
	  to BFrFile_MapClassic (read into heap) if mmap fails.

	Copyright (c) 2026 Cronocide. MIT License — see COPYRIGHT at the repo root.
	(Original port file; contains no Bungie-authored code.)
*/

#if UUmPlatform == UUmPlatform_Linux

#include "BFW.h"
#include "BFW_FileManager.h"
#include "BFW_AppUtilities.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#if defined(__has_include)
#  if __has_include(<sys/mman.h>)
#    include <sys/mman.h>
#    define ONI_HAVE_MMAP 1
#  endif
#endif
#ifndef ONI_HAVE_MMAP
/* newlib (Switch): no mmap; BFrFile_Map falls back to BFrFile_MapClassic */
#  define MAP_FAILED ((void *)-1)
#endif
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <time.h>

/* ==========================================================================
 * Forward declarations (BFW_FileManager_Common.c owns these)
 * ========================================================================== */

/* defined in BFW_FileManager_Common.c */
extern UUtError BFrFile_MapClassic(BFtFileRef *inFileRef,
	UUtUns32 inOffset, BFtFile **outFile, void **outPtr, UUtUns32 *outSize);

/* ==========================================================================
 * Internal struct definitions
 * ========================================================================== */

struct BFtFileMapping
{
	char		name[BFcMaxPathLength];
	int			mmapFd;				/* >= 0 when using mmap; -1 for classic */
	BFtFile		*classicFile;		/* non-NULL when using MapClassic fallback */
	void		*mmapBase;			/* the base pointer returned by mmap */
	size_t		mmapLength;			/* length passed to mmap */
	void		*ptr;				/* user-visible base (may be mmapBase + offset) */
};

struct BFtFileIterator
{
	BFtFileRef	fileRef;			/* directory path (trailing '/') */
	DIR			*dir;				/* opendir handle, NULL until first _Next */
	char		*prefix;			/* may be NULL */
	char		*suffix;			/* may be NULL */
};

/* ==========================================================================
 * Internal helpers
 * ========================================================================== */

/*
 * BFiCheckFileNameValid - same filter as Win32: skip "." and "..",
 * and optionally check case-insensitive prefix/suffix.
 */
static UUtBool
BFiCheckFileNameValid(
	const char	*inFileName,
	const char	*inPrefix,
	const char	*inSuffix)
{
	if (!strcmp(inFileName, "."))  return UUcFalse;
	if (!strcmp(inFileName, "..")) return UUcFalse;

	if (inPrefix != NULL) {
		if (UUrString_CompareLen_NoCase(inPrefix, inFileName, strlen(inPrefix)) != 0)
			return UUcFalse;
	}

	if (inSuffix != NULL) {
		size_t namelen = strlen(inFileName);
		size_t suflen  = strlen(inSuffix);
		if (namelen < suflen) return UUcFalse;
		if (UUrString_Compare_NoCase(inSuffix, inFileName + namelen - suflen) != 0)
			return UUcFalse;
	}

	return UUcTrue;
}

/*
 * BFiStat - stat a path, returning 0 on success.
 */
static int
BFiStat(const char *inPath, struct stat *outStat)
{
	return stat(inPath, outStat);
}

/*
 * BFiFind_CaseInsensitive - when an exact-case stat/open fails on a
 * case-sensitive filesystem, scan the parent directory for a matching
 * entry using a case-insensitive comparison.  Fills outResult (size
 * BFcMaxPathLength) with the corrected full path.  Returns 0 on success,
 * -1 if not found.
 *
 * Strategy:
 *   1. Split inPath at the last '/'.
 *   2. stat the parent - if that fails, give up (parent truly missing).
 *   3. opendir the parent, scan for case-insensitive leaf match.
 *   4. If found, build corrected full path in outResult.
 */
static int
BFiFind_CaseInsensitive(const char *inPath, char *outResult)
{
	char		dirPart[BFcMaxPathLength];
	const char	*leafPart;
	char		*lastSlash;
	DIR			*d;
	struct dirent *de;
	int			found = 0;

	if (!inPath || !inPath[0]) return -1;

	/* Copy so we can mutate */
	UUrString_Copy(dirPart, inPath, BFcMaxPathLength);

	lastSlash = strrchr(dirPart, '/');
	if (lastSlash == NULL) {
		/* No directory component - leaf is relative to cwd */
		leafPart = inPath;
		dirPart[0] = '.';
		dirPart[1] = '\0';
	} else if (lastSlash == dirPart) {
		/* Root-level file: "/foo" */
		leafPart = inPath + 1;
		dirPart[1] = '\0';
	} else {
		leafPart = lastSlash + 1;
		*lastSlash = '\0';
	}

	d = opendir(dirPart);
	if (d == NULL) return -1;

	while ((de = readdir(d)) != NULL) {
		if (UUrString_Compare_NoCase(de->d_name, leafPart) == 0) {
			/* Build corrected path */
			if (dirPart[0] == '.' && dirPart[1] == '\0') {
				UUrString_Copy(outResult, de->d_name, BFcMaxPathLength);
			} else {
				snprintf(outResult, BFcMaxPathLength, "%s/%s", dirPart, de->d_name);
			}
			found = 1;
			break;
		}
	}
	closedir(d);

	return found ? 0 : -1;
}

/*
 * BFiStatWithFallback - stat path; on failure try case-insensitive scan.
 * If fallback succeeds, copies corrected path into outCorrected and uses it.
 * Returns 0 on success, -1 on failure.
 */
static int
BFiStatWithFallback(const char *inPath, struct stat *outStat, char *outCorrected)
{
	if (stat(inPath, outStat) == 0) {
		if (outCorrected) UUrString_Copy(outCorrected, inPath, BFcMaxPathLength);
		return 0;
	}

	/* Try case-insensitive fallback */
	if (outCorrected) {
		if (BFiFind_CaseInsensitive(inPath, outCorrected) == 0) {
			if (stat(outCorrected, outStat) == 0)
				return 0;
		}
	}

	return -1;
}

/*
 * BFiFileRef_PathNameExists - check that the directory portion of a path
 * exists (mirrors the Win32 impl; we just stat the path itself since on
 * Linux a partial stat failure means the dir is missing too).
 */
static UUtBool
BFiFileRef_PathNameExists(const char *inPath)
{
	char		buf[BFcMaxPathLength];
	char		*lastSlash;
	struct stat	st;

	UUrString_Copy(buf, inPath, BFcMaxPathLength);
	lastSlash = strrchr(buf, '/');

	if (lastSlash && lastSlash > buf) {
		*lastSlash = '\0';
		if (stat(buf, &st) != 0) {
			return UUcFalse;
		}
	}

	return UUcTrue;
}

/* ==========================================================================
 * BFtFileRef functions
 * ========================================================================== */

UUtError
BFrFileRef_Set(
	BFtFileRef		*inFileRef,
	const char		*inFileName)
{
	const char *leaf;

	UUmAssert(NULL != inFileRef);
	UUmAssert(NULL != inFileName);

	if (strlen(inFileName) >= BFcMaxPathLength) {
		UUmError_ReturnOnErrorMsg(UUcError_Generic, "Path name too long");
	}

	if (BFiFileRef_PathNameExists(inFileName) == UUcFalse) {
		return BFcError_FileNotFound;
	}

	UUrString_Copy(inFileRef->name, inFileName, BFcMaxPathLength);

	leaf = BFrPath_To_Name((char *)inFileRef->name);
	if (strlen(leaf) >= BFcMaxFileNameLength) {
		UUmError_ReturnOnErrorMsgP(
			UUcError_Generic,
			"Filename \"%s\" too long, max length is %d",
			(UUtUns32)leaf, BFcMaxFileNameLength - 1, 0);
	}

	return UUcError_None;
}

void
BFrFileRef_Dispose(
	BFtFileRef	*inFileRef)
{
	UUmAssert(inFileRef != NULL);
	UUrMemory_Block_Delete(inFileRef);
}

UUtError
BFrFileRef_Duplicate(
	const BFtFileRef	*inOrigFileRef,
	BFtFileRef			**outNewFileRef)
{
	UUmAssert(inOrigFileRef != NULL);
	UUmAssert(outNewFileRef != NULL);

	return BFrFileRef_MakeFromName(inOrigFileRef->name, outNewFileRef);
}

const char *
BFrFileRef_GetLeafName(
	const BFtFileRef	*inFileRef)
{
	UUmAssert(inFileRef != NULL);
	return BFrPath_To_Name((char *)inFileRef->name);
}

const char *
BFrFileRef_GetFullPath(
	const BFtFileRef	*inFileRef)
{
	return inFileRef->name;
}

/*
 * BFrFileRef_SetName - if inName is absolute, replace; otherwise replace leaf.
 * Mirrors Win32 behaviour exactly.
 */
UUtError
BFrFileRef_SetName(
	BFtFileRef		*inFileRef,
	const char		*inName)
{
	const char *leaf;

	UUmAssert(inFileRef != NULL);
	UUmAssert(inName != NULL);

	if (BFrPath_IsAbsolute(inName)) {
		if (strlen(inName) >= BFcMaxPathLength) {
			UUmError_ReturnOnErrorMsg(UUcError_Generic, "Path name too long");
		}
		UUrString_Copy(inFileRef->name, inName, BFcMaxPathLength);
	} else {
		char *leafInRef = BFrPath_To_Name(inFileRef->name);
		size_t prefixLen = (size_t)(leafInRef - inFileRef->name);

		if (prefixLen + strlen(inName) >= BFcMaxPathLength) {
			UUmError_ReturnOnErrorMsg(UUcError_Generic, "Path name too long");
		}
		UUrString_Copy(leafInRef, inName, BFcMaxPathLength - prefixLen);
	}

	leaf = BFrPath_To_Name((char *)inFileRef->name);
	if (strlen(leaf) >= BFcMaxFileNameLength) {
		UUmError_ReturnOnErrorMsgP(
			UUcError_Generic,
			"Filename \"%s\" too long, max length is %d",
			(UUtUns32)leaf, BFcMaxFileNameLength - 1, 0);
	}

	if (BFiFileRef_PathNameExists(inFileRef->name) == UUcFalse) {
		return BFcError_FileNotFound;
	}

	return UUcError_None;
}

UUtBool
BFrFileRef_FileExists(
	BFtFileRef	*inFileRef)
{
	struct stat st;
	char corrected[BFcMaxPathLength];

	if (BFiStatWithFallback(inFileRef->name, &st, corrected) == 0) {
		/* Update the stored name to the corrected case so future opens succeed */
		if (strcmp(corrected, inFileRef->name) != 0) {
			UUrString_Copy(inFileRef->name, corrected, BFcMaxPathLength);
		}
		return UUcTrue;
	}
	return UUcFalse;
}

UUtBool
BFrFileRef_IsDirectory(
	BFtFileRef	*inFileRef)
{
	struct stat st;
	char corrected[BFcMaxPathLength];

	if (BFiStatWithFallback(inFileRef->name, &st, corrected) != 0)
		return UUcFalse;

	/* Update to corrected case */
	if (strcmp(corrected, inFileRef->name) != 0) {
		UUrString_Copy(inFileRef->name, corrected, BFcMaxPathLength);
	}

	return S_ISDIR(st.st_mode) ? UUcTrue : UUcFalse;
}

UUtBool
BFrFileRef_IsLocked(
	BFtFileRef	*inFileRef)
{
	struct stat st;
	char corrected[BFcMaxPathLength];

	if (BFiStatWithFallback(inFileRef->name, &st, corrected) != 0)
		return UUcFalse;

	/* Read-only if we lack write permission */
	return (access(inFileRef->name, W_OK) != 0) ? UUcTrue : UUcFalse;
}

UUtBool
BFrFileRef_IsEqual(
	const BFtFileRef	*inFileRef1,
	const BFtFileRef	*inFileRef2)
{
	return (UUrString_Compare_NoCase(inFileRef1->name, inFileRef2->name) == 0)
		? UUcTrue : UUcFalse;
}

UUtError
BFrFileRef_GetParentDirectory(
	BFtFileRef	*inFileRef,
	BFtFileRef	**outParentDirectory)
{
	char		path[BFcMaxPathLength];
	char		*lastSlash;

	UUmAssert(inFileRef);
	UUmAssert(outParentDirectory);

	*outParentDirectory = NULL;

	UUrString_Copy(path, inFileRef->name, BFcMaxPathLength);

	lastSlash = strrchr(path, '/');
	if (lastSlash == NULL) {
		return UUcError_Generic;
	}
	lastSlash[0] = '\0';

	return BFrFileRef_MakeFromName(path, outParentDirectory);
}

UUtError
BFrFileRef_GetModTime(
	BFtFileRef	*inFileRef,
	UUtUns32	*outSecsSince1900)
{
	struct stat st;
	char corrected[BFcMaxPathLength];

	if (!BFrFileRef_FileExists(inFileRef))
		return BFcError_FileNotFound;

	if (BFiStatWithFallback(inFileRef->name, &st, corrected) != 0)
		return BFcError_FileNotFound;

	/*
	 * st_mtime is seconds since 1970-01-01 (Unix epoch).
	 * The game uses seconds since 1900-01-01.
	 * Delta from 1900 to 1970 = 70 years (including leap years).
	 * 70 years * 365.25 days * 86400 seconds ~ 2208988800 seconds.
	 * Same offset the Mac code used (UUc1904_To_1900_era_offset covers 1904...).
	 * We use the standard Unix→1900 offset.
	 */
	*outSecsSince1900 = (UUtUns32)((UUtUns32)st.st_mtime + 2208988800UL);

	return UUcError_None;
}

/* ==========================================================================
 * File create / delete / open / close
 * ========================================================================== */

UUtError
BFrFile_Create(
	BFtFileRef	*inFileRef)
{
	FILE *f;

	UUmAssert(inFileRef != NULL);
	UUmAssert(inFileRef->name[0] != '\0');

	remove(inFileRef->name);

	f = fopen(inFileRef->name, "wb");
	if (f == NULL) return UUcError_Generic;

	fclose(f);
	return UUcError_None;
}

UUtError
BFrFile_Delete(
	BFtFileRef	*inFileRef)
{
	UUmAssert(inFileRef != NULL);
	remove(inFileRef->name);
	return UUcError_None;
}

UUtError
BFrFile_Open(
	BFtFileRef	*inFileRef,
	char		*inMode,
	BFtFile		**outFile)
{
	const char	*mungedMode;
	char		corrected[BFcMaxPathLength];
	struct stat	st;

	UUmAssert(inFileRef != NULL);
	UUmAssert(inFileRef->name[0] != '\0');
	UUmAssert(inMode != NULL);
	UUmAssert(outFile != NULL);

	if (!strcmp("r", inMode)) {
		mungedMode = "rb";
	} else if (!strcmp("w", inMode)) {
		mungedMode = "wb";
	} else if (!strcmp("rw", inMode)) {
		mungedMode = "rb+";
	} else {
		UUmError_ReturnOnErrorMsg(UUcError_Generic, "Illegal file mode");
	}

	*outFile = (BFtFile *)fopen(inFileRef->name, mungedMode);

	if (*outFile == NULL) {
		/*
		 * Exact-case open failed. Try case-insensitive fallback for read
		 * modes. For write modes we also try - the file may exist with a
		 * different case. If the parent directory doesn't exist we'll fail
		 * anyway.
		 */
		if (BFiStatWithFallback(inFileRef->name, &st, corrected) == 0 &&
		    strcmp(corrected, inFileRef->name) != 0)
		{
			/* Update stored name and retry */
			UUrString_Copy(inFileRef->name, corrected, BFcMaxPathLength);
			*outFile = (BFtFile *)fopen(inFileRef->name, mungedMode);
		}

		if (*outFile == NULL) {
			return BFcError_FileNotFound;
		}
	}

	return UUcError_None;
}

UUtError
BFrFile_Flush(
	BFtFile	*inFile)
{
	UUmAssert(NULL != inFile);
	fflush((FILE *)inFile);
	return UUcError_None;
}

void
BFrFile_Close(
	BFtFile	*inFile)
{
	UUmAssert(NULL != inFile);
	fclose((FILE *)inFile);
}

/* ==========================================================================
 * File read / write / seek / size
 * ========================================================================== */

UUtError
BFrFile_GetLength(
	BFtFile		*inFile,
	UUtUns32	*outLength)
{
	fpos_t currentPos;

	UUmAssert(NULL != inFile);
	UUmAssert(NULL != outLength);

	if (fgetpos((FILE *)inFile, &currentPos) != 0) {
		UUmError_ReturnOnError(UUcError_Generic);
	}
	if (fseek((FILE *)inFile, 0, SEEK_END) != 0) {
		UUmError_ReturnOnError(UUcError_Generic);
	}
	*outLength = (UUtUns32)ftell((FILE *)inFile);
	if (fsetpos((FILE *)inFile, &currentPos) != 0) {
		UUmError_ReturnOnError(UUcError_Generic);
	}

	return UUcError_None;
}

UUtError
BFrFile_GetPos(
	BFtFile		*inFile,
	UUtUns32	*outPos)
{
	UUmAssert(inFile != NULL);
	UUmAssertWritePtr(outPos, sizeof(UUtUns32));

	*outPos = (UUtUns32)ftell((FILE *)inFile);
	return UUcError_None;
}

UUtError
BFrFile_SetEOF(
	BFtFile		*inFile)
{
	/* Mirror Win32 stub - no-op */
	(void)inFile;
	return UUcError_None;
}

UUtError
BFrFile_SetPos(
	BFtFile		*inFile,
	UUtUns32	inPos)
{
	int result;
	UUmAssert(inFile != NULL);
	result = fseek((FILE *)inFile, (long)inPos, SEEK_SET);
	return (result == 0) ? UUcError_None : UUcError_Generic;
}

UUtError
BFrFile_Read(
	BFtFile		*inFile,
	UUtUns32	inLength,
	void		*inData)
{
	size_t count;

	if (inLength == 0) return UUcError_None;

	UUmAssert(NULL != inFile);
	UUmAssert(NULL != inData);

	count = fread(inData, 1, (size_t)inLength, (FILE *)inFile);
	/* mirror Win32: always return None (match original intent) */
	return UUcError_None;
}

UUtError
BFrFile_Write(
	BFtFile		*inFile,
	UUtUns32	inLength,
	void		*inData)
{
	size_t count;

	UUmAssert(NULL != inFile);
	UUmAssert((NULL != inData) || (0 == inLength));

	if (inLength == 0) return UUcError_None;

	count = fwrite(inData, 1, (size_t)inLength, (FILE *)inFile);
	/* mirror Win32: always return None */
	return UUcError_None;
}

/* ==========================================================================
 * Async stubs (synchronous implementation, same as Mac)
 * ========================================================================== */

UUtError
BFrFile_Async_Read(
	BFtFile				*inFile,
	UUtUns32			inLength,
	void				*inDataPtr,
	BFtCompletion_Func	inCompletionFunc,
	void				*inRefCon)
{
	UUtError error = BFrFile_Read(inFile, inLength, inDataPtr);
	if (inCompletionFunc) inCompletionFunc(inRefCon);
	return error;
}

UUtError
BFrFile_Async_Write(
	BFtFile				*inFile,
	UUtUns32			inLength,
	void				*inDataPtr,
	BFtCompletion_Func	inCompletionFunc,
	void				*inRefCon)
{
	UUtError error = BFrFile_Write(inFile, inLength, inDataPtr);
	if (inCompletionFunc) inCompletionFunc(inRefCon);
	return error;
}

UUtError
BFrFile_Async_ReadPos(
	BFtFile				*inFile,
	UUtUns32			inStartPos,
	UUtUns32			inLength,
	void				*inDataPtr,
	BFtCompletion_Func	inCompletionFunc,
	void				*inRefCon)
{
	UUtError error = BFrFile_ReadPos(inFile, inStartPos, inLength, inDataPtr);
	if (inCompletionFunc) inCompletionFunc(inRefCon);
	return error;
}

UUtError
BFrFile_Async_WritePos(
	BFtFile				*inFile,
	UUtUns32			inStartPos,
	UUtUns32			inLength,
	void				*inDataPtr,
	BFtCompletion_Func	inCompletionFunc,
	void				*inRefCon)
{
	UUtError error = BFrFile_WritePos(inFile, inStartPos, inLength, inDataPtr);
	if (inCompletionFunc) inCompletionFunc(inRefCon);
	return error;
}

/* ==========================================================================
 * File mapping (mmap preferred, MapClassic fallback)
 * ========================================================================== */

UUtError
BFrFile_Map(
	BFtFileRef		*inFileRef,
	UUtUns32		inOffset,
	BFtFileMapping	**outMappingRef,
	void			**outPtr,
	UUtUns32		*outSize)
{
	BFtFileMapping	*mappingRef = NULL;
	int				fd = -1;
	struct stat		st;
	void			*addr = MAP_FAILED;
	char			corrected[BFcMaxPathLength];
	UUtError		error;

	UUmAssertReadPtr(inFileRef, sizeof(*inFileRef));
	UUmAssertWritePtr(outMappingRef, sizeof(*outMappingRef));
	UUmAssertWritePtr(outPtr, sizeof(*outPtr));

	mappingRef = UUrMemory_Block_New(sizeof(BFtFileMapping));
	if (NULL == mappingRef) {
		error = UUcError_OutOfMemory;
		goto fallback;
	}

	/* Resolve case-insensitive name */
	if (BFiStatWithFallback(inFileRef->name, &st, corrected) != 0) {
		UUrMemory_Block_Delete(mappingRef);
		return BFcError_FileNotFound;
	}
	if (strcmp(corrected, inFileRef->name) != 0) {
		UUrString_Copy(inFileRef->name, corrected, BFcMaxPathLength);
	}

	fd = open(inFileRef->name, O_RDONLY);
	if (fd < 0) {
		error = BFcError_FileNotFound;
		goto fallback;
	}

	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		close(fd);
		fd = -1;
		error = UUcError_Generic;
		goto fallback;
	}

	if ((UUtUns32)st.st_size <= inOffset) {
		/* Empty or offset past end: let classic handle it */
		close(fd);
		fd = -1;
		error = UUcError_Generic;
		goto fallback;
	}

	/*
	 * mmap the whole file with MAP_PRIVATE (copy-on-write semantics matching
	 * the Win32 FILE_MAP_COPY behaviour). The game may write into mapped data
	 * during fixup; MAP_PRIVATE keeps those writes from affecting the file.
	 */
#ifdef ONI_HAVE_MMAP
	addr = mmap(NULL, (size_t)st.st_size, PROT_READ | PROT_WRITE,
	            MAP_PRIVATE, fd, 0);
#else
	addr = MAP_FAILED;
#endif
	close(fd);
	fd = -1;

	if (addr == MAP_FAILED) {
		error = UUcError_Generic;
		goto fallback;
	}

	UUrString_Copy(mappingRef->name, inFileRef->name, BFcMaxPathLength);
	mappingRef->mmapFd       = -1;          /* fd already closed */
	mappingRef->classicFile  = NULL;
	mappingRef->mmapBase     = addr;
	mappingRef->mmapLength   = (size_t)st.st_size;
	mappingRef->ptr          = (UUtUns8 *)addr + inOffset;

	*outMappingRef = mappingRef;
	*outPtr        = mappingRef->ptr;
	*outSize       = (UUtUns32)(st.st_size - inOffset);

	return UUcError_None;

fallback:
	/* Fall back to read-into-heap (mirrors Win32's BFrFile_Map_Default) */
	if (mappingRef == NULL) {
		mappingRef = UUrMemory_Block_New(sizeof(BFtFileMapping));
		if (NULL == mappingRef) return UUcError_OutOfMemory;
	}

	{
		BFtFile		*file     = NULL;
		void		*ptr      = NULL;
		UUtUns32	size      = 0;

		error = BFrFile_MapClassic(inFileRef, inOffset, &file, &ptr, &size);
		if (error != UUcError_None) {
			UUrMemory_Block_Delete(mappingRef);
			return error;
		}

		UUrString_Copy(mappingRef->name, inFileRef->name, BFcMaxPathLength);
		mappingRef->mmapFd       = -1;
		mappingRef->classicFile  = file;
		mappingRef->mmapBase     = NULL;
		mappingRef->mmapLength   = 0;
		mappingRef->ptr          = ptr;

		*outMappingRef = mappingRef;
		*outPtr        = ptr;
		*outSize       = size;
	}

	return UUcError_None;
}

void
BFrFile_UnMap(
	BFtFileMapping	*inMapping)
{
	UUmAssertReadPtr(inMapping, sizeof(*inMapping));

	if (inMapping->mmapBase != NULL) {
		/* mmap path */
#ifdef ONI_HAVE_MMAP
		munmap(inMapping->mmapBase, inMapping->mmapLength);
#endif
	} else if (inMapping->classicFile != NULL) {
		/* MapClassic path */
		BFrFile_Close(inMapping->classicFile);
		if (inMapping->ptr != NULL) {
			UUrMemory_Block_Delete(inMapping->ptr);
		}
	}

	UUrMemory_Block_Delete(inMapping);
}

/* ==========================================================================
 * Directory listing
 * ========================================================================== */

UUtError
BFrDirectory_GetFileList(
	BFtFileRef	*inDirectoryRef,
	char		*inPrefix,
	char		*inSuffix,
	UUtUns16	inMaxFiles,
	UUtUns16	*outNumFiles,
	BFtFileRef	**outFileRefArray)
{
	UUtError			error;
	DIR					*d;
	struct dirent		*de;
	UUtUns16			count = 0;
	char				fullPath[BFcMaxPathLength];
	BFtFileRef			*newFileRef;
	AUtSharedStringArray *stringArray;
	UUtUns32			newIndex;
	UUtUns32			num, itr;
	UUtUns32			*sortedIndexList;
	AUtSharedString		*strings;

	*outNumFiles = 0;

	/* Resolve case on directory itself */
	(void)BFrFileRef_FileExists(inDirectoryRef);

	d = opendir(inDirectoryRef->name);
	if (d == NULL) {
		return UUcError_None;  /* empty, not an error (matches Win32 behaviour) */
	}

	stringArray = AUrSharedStringArray_New();
	if (stringArray == NULL) {
		closedir(d);
		return UUcError_OutOfMemory;
	}

	while ((de = readdir(d)) != NULL) {
		size_t dirLen;
		if (count >= inMaxFiles) break;

		if (!BFiCheckFileNameValid(de->d_name, inPrefix, inSuffix))
			continue;

		dirLen = strlen(inDirectoryRef->name);
		if (dirLen > 0 && inDirectoryRef->name[dirLen - 1] == '/') {
			snprintf(fullPath, BFcMaxPathLength, "%s%s",
			         inDirectoryRef->name, de->d_name);
		} else {
			snprintf(fullPath, BFcMaxPathLength, "%s/%s",
			         inDirectoryRef->name, de->d_name);
		}

		error = BFrFileRef_MakeFromName(fullPath, &newFileRef);
		if (error != UUcError_None) {
			UUmError_ReturnOnErrorMsg(error, "Could not create file ref");
		}

		error = AUrSharedStringArray_AddString(
			stringArray, de->d_name, (UUtUns32)newFileRef, &newIndex);
		if (error != UUcError_None) {
			UUmError_ReturnOnErrorMsg(error, "Could not add file ref to string array");
		}

		count++;
	}
	closedir(d);

	*outNumFiles = count;

	num             = AUrSharedStringArray_GetNum(stringArray);
	strings         = AUrSharedStringArray_GetList(stringArray);
	sortedIndexList = AUrSharedStringArray_GetSortedIndexList(stringArray);

	for (itr = 0; itr < num; itr++) {
		outFileRefArray[itr] = (BFtFileRef *)strings[sortedIndexList[itr]].data;
	}

	AUrSharedStringArray_Delete(stringArray);

	return UUcError_None;
}

/* ==========================================================================
 * File Iterator
 * ========================================================================== */

UUtError
BFrDirectory_FileIterator_New(
	BFtFileRef			*inDirectoryRef,
	char				*inPrefix,
	char				*inSuffix,
	BFtFileIterator		**outFileIterator)
{
	BFtFileIterator	*iter;

	UUmAssert(NULL != inDirectoryRef);
	UUmAssert(NULL != outFileIterator);

	iter = UUrMemory_Block_New(sizeof(BFtFileIterator));
	if (iter == NULL) return UUcError_OutOfMemory;

	/* Resolve case on directory */
	(void)BFrFileRef_FileExists(inDirectoryRef);

	iter->fileRef = *inDirectoryRef;

	/* Ensure trailing slash (like Win32) */
	{
		size_t len = strlen(iter->fileRef.name);
		if (len > 0 && iter->fileRef.name[len - 1] != '/') {
			if (len + 1 < BFcMaxPathLength) {
				iter->fileRef.name[len]     = '/';
				iter->fileRef.name[len + 1] = '\0';
			}
		}
	}

	iter->dir    = NULL;   /* opened lazily on first _Next */
	iter->prefix = inPrefix;
	iter->suffix = inSuffix;

	*outFileIterator = iter;
	return UUcError_None;
}

UUtError
BFrDirectory_FileIterator_Next(
	BFtFileIterator		*inFileIterator,
	BFtFileRef			*outFileRef)
{
	struct dirent	*de;

	UUmAssert(NULL != inFileIterator);

	/* Open the directory on the first call */
	if (inFileIterator->dir == NULL) {
		/* Strip the trailing '/' for opendir (Linux is fine with it, but be safe) */
		char	dirPath[BFcMaxPathLength];
		size_t	len;

		UUrString_Copy(dirPath, inFileIterator->fileRef.name, BFcMaxPathLength);
		len = strlen(dirPath);
		if (len > 1 && dirPath[len - 1] == '/') dirPath[len - 1] = '\0';

		inFileIterator->dir = opendir(dirPath);
		if (inFileIterator->dir == NULL) return UUcError_Generic;
	}

	while ((de = readdir(inFileIterator->dir)) != NULL) {
		size_t dirLen;
		if (!BFiCheckFileNameValid(de->d_name, inFileIterator->prefix, inFileIterator->suffix))
			continue;

		/* fileRef.name already has a trailing '/' (ensured in _New) */
		dirLen = strlen(inFileIterator->fileRef.name);
		if (dirLen > 0 && inFileIterator->fileRef.name[dirLen - 1] == '/') {
			snprintf(outFileRef->name, BFcMaxPathLength, "%s%s",
			         inFileIterator->fileRef.name, de->d_name);
		} else {
			snprintf(outFileRef->name, BFcMaxPathLength, "%s/%s",
			         inFileIterator->fileRef.name, de->d_name);
		}

		return UUcError_None;
	}

	/* End of directory */
	return UUcError_Generic;
}

void
BFrDirectory_FileIterator_Delete(
	BFtFileIterator	*inFileIterator)
{
	UUmAssert(NULL != inFileIterator);

	if (inFileIterator->dir != NULL) {
		closedir(inFileIterator->dir);
		inFileIterator->dir = NULL;
	}

	UUrMemory_Block_Delete(inFileIterator);
}

/* ==========================================================================
 * Directory create / delete
 * ========================================================================== */

UUtError
BFrDirectory_DeleteContentsOnly(
	BFtFileRef	*inDirectoryRef)
{
	UUtError		error;
	BFtFileIterator	*fileIterator;
	BFtFileRef		curFileRef;

	error = BFrDirectory_FileIterator_New(inDirectoryRef, NULL, NULL, &fileIterator);
	UUmError_ReturnOnError(error);

	while (1) {
		error = BFrDirectory_FileIterator_Next(fileIterator, &curFileRef);
		if (error != UUcError_None) break;

		if (BFrFileRef_IsDirectory(&curFileRef)) {
			BFrDirectory_DeleteDirectoryAndContents(&curFileRef);
		} else {
			BFrFile_Delete(&curFileRef);
		}
	}

	BFrDirectory_FileIterator_Delete(fileIterator);
	return UUcError_None;
}

UUtError
BFrDirectory_DeleteDirectoryAndContents(
	BFtFileRef	*inDirectoryRef)
{
	UUtError error;

	error = BFrDirectory_DeleteContentsOnly(inDirectoryRef);
	UUmError_ReturnOnError(error);

	if (rmdir(inDirectoryRef->name) != 0)
		return UUcError_Generic;

	return UUcError_None;
}

UUtError
BFrDirectory_Create(
	BFtFileRef	*inDirRef,
	char		*inDirName)
{
	char	buffer[BFcMaxPathLength];

	if (inDirName == NULL) {
		if (mkdir(inDirRef->name, 0755) != 0) return UUcError_Generic;
	} else {
		snprintf(buffer, BFcMaxPathLength, "%s/%s", inDirRef->name, inDirName);
		if (mkdir(buffer, 0755) != 0) return UUcError_Generic;
	}

	return UUcError_None;
}

#endif /* UUmPlatform == UUmPlatform_Linux */
