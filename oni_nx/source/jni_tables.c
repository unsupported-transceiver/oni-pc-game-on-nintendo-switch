/* jni_tables.c -- Oni has no Java side: the JNI tables the runtime's
 * jni_core.c expects, all empty. The loader/JNI machinery is dormant in
 * this port (the engine is linked in, not loaded). MIT.
 */
#include "jni.h"
#include "imports.h"

const JMethodDef jni_method_defs[] = { { NULL, NULL, NULL, NULL } };
const JFieldDef jni_field_defs[] = { { NULL, NULL, NULL, 0, NULL } };
const char *const jni_class_supers[][2] = { { NULL, NULL } };
const char *const jni_missing_classes[] = { NULL };

DynLibFunction dcr_imports[] = { { { 0 }, 0 } };
int dcr_imports_count = 0;
