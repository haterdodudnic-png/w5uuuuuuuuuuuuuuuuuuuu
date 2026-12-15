#pragma once
#define SIG2STR_MAX 32
extern int sig2str(int, char *);
extern int str2sig(const char *, int *);
extern int syscall_yield(void);
/* glibc rejeita dlopen(x, 0): o Homura usa 0 como "padrão" */
#include <dlfcn.h>
#define dlopen(f, m) dlopen((f), (m) ? (m) : (RTLD_NOW | RTLD_GLOBAL))
