/*
 * loader-arch.h: Contiki's program loader on ELKS (loader-elks.c).
 * A program on disk is a module: its code goes into a segment of its
 * own, its data into the desktop's data segment, as on the C64.
 */
#ifndef __LOADER_ARCH_H__
#define __LOADER_ARCH_H__

unsigned char loader_arch_load(const char *name, char *arg);
void loader_arch_unload(void);
void loader_arch_free(void);
unsigned char loader_arch_running(const char *name);
unsigned char loader_arch_kept(const char *name);

#define LOADER_LOAD(name, arg) loader_arch_load(name, arg)
#define LOADER_UNLOAD()        loader_arch_unload()

#endif /* __LOADER_ARCH_H__ */
