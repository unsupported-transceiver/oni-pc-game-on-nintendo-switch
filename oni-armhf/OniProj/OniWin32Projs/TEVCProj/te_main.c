/*
 * Linux driver for the Template Extractor (TEVCProj had no main() in this dump).
 * Calls TErRun(), which reads ../../TemplateFileList.txt (relative to CWD) and
 * writes templatechecksum.c. Run with CWD = OniProj/OniWin32Projs/TEVCProj so the
 * ../.. and ../../../BungieFrameWork paths resolve. See AGENTS.md §0b.
 */
#include <stdio.h>
#include <stdarg.h>

#include "BFW.h"
#include "TemplateExtractor.h"

/* --- minimal stubs for the few Imp_* symbols TemplateExtractor.c references
 *     (it includes Imp_Common.h but only uses Imp_PrintWarning + the IMPg error
 *     flags via the IMPmError_* macros). We do NOT link the Imp tool. --- */
UUtBool		IMPgSuppressErrors = UUcFalse;
UUtUns32	IMPgSuppressedWarnings = 0;
UUtUns32	IMPgSuppressedErrors = 0;

void UUcArglist_Call
Imp_PrintWarning(const char *format, ...)
{
	va_list ap;
	va_start(ap, format);
	vfprintf(stderr, format, ap);
	va_end(ap);
	fprintf(stderr, "\n");
}

/* BFW_Utility.c calls the debugger-symbol init/term; the extractor needs neither. */
UUtError DSrInitialize(void) { return UUcError_None; }
void     DSrTerminate(void) { }

int UUcExternal_Call
main(int argc, char *argv[])
{
	UUtError error;

	(void)argc; (void)argv;

	error = TErRun();
	if (error != UUcError_None) {
		fprintf(stderr, "TErRun failed: error %d\n", (int)error);
		return 1;
	}

	fprintf(stderr, "Template extraction complete.\n");
	return 0;
}
