#pragma once
/* HomuraOS/Linux: shm_obtain/shm_release sobre POSIX shm (/dev/shm) */
#include <sys/types.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
extern void * shm_obtain(const char * path, size_t * size);
extern int shm_release(const char * path);
#ifdef __cplusplus
}
#endif
