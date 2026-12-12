/*
 * dlfcn.h -- stub for newlib (Nintendo Switch). gl4es includes <dlfcn.h>
 * unconditionally on non-Windows; with NO_LOADER the functions are never
 * called (proc lookup goes through set_getprocaddress), so inlines suffice.
 */
#ifndef ONI_SWITCH_DLFCN_STUB_H
#define ONI_SWITCH_DLFCN_STUB_H

#define RTLD_LAZY   0x00001
#define RTLD_NOW    0x00002
#define RTLD_GLOBAL 0x00100
#define RTLD_LOCAL  0x00000

static inline void *dlopen(const char *filename, int flags)
{
	(void)filename; (void)flags;
	return (void *)0;
}

static inline void *dlsym(void *handle, const char *symbol)
{
	(void)handle; (void)symbol;
	return (void *)0;
}

static inline int dlclose(void *handle)
{
	(void)handle;
	return 0;
}

static inline char *dlerror(void)
{
	return (char *)"dlfcn stub: no dynamic loading";
}

typedef struct {
	const char *dli_fname;
	void       *dli_fbase;
	const char *dli_sname;
	void       *dli_saddr;
} Dl_info;

static inline int dladdr(const void *addr, Dl_info *info)
{
	(void)addr; (void)info;
	return 0;
}

#endif /* ONI_SWITCH_DLFCN_STUB_H */
