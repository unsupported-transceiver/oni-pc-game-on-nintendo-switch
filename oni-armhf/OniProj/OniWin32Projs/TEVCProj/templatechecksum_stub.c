/*
 * Bootstrap stub for building the Template Extractor.
 *
 * The extractor GENERATES the real templatechecksum.c (defining these 4 symbols
 * with actual data), but it also links against them (it writes to
 * TMgTemplateDefinitionArray at runtime). Chicken-and-egg — so we bootstrap with
 * these empty definitions, build+run the extractor, and use its real output for
 * the game build. (See AGENTS.md §0b and hogsy/OniFoxed issue #10.)
 */
#include "BFW.h"
#include "BFW_TemplateManager.h"
#include "BFW_TM_Private.h"

UUtUns64				TMgTemplateChecksum = 0;
UUtUns32				TMgNumTemplateDefinitions = 0;
TMtTemplateDefinition*	TMgTemplateDefinitionArray = NULL;

void
TMrTemplate_BuildList(void)
{
}
