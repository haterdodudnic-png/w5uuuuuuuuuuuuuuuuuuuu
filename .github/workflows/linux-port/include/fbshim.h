#pragma once
/* Incluído com -include apenas em lib/graphics.c:
 * traduz os ioctls IO_VID_* do kernel Homura para o fbdev do Linux. */
#include <sys/ioctl.h>
#include <kernel/video.h>
extern int homura_fb_ioctl(int fd, unsigned long req, ...);
#define ioctl(fd, req, ...) homura_fb_ioctl((fd), (req), ##__VA_ARGS__)
extern int homura_fb_open(const char * path, int flags);
#include <fcntl.h>
#define open(path, ...) homura_fb_open((path), __VA_ARGS__)
