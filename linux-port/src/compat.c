/**
 * HomuraOS/Linux - camada de compatibilidade
 *  - fswait/fswait2/fswait3  (poll)
 *  - sysfunc                 (subconjunto)
 *  - shm_obtain/shm_release  (POSIX shm)
 *  - homura_fb_ioctl         (fbdev do Linux)
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <linux/fb.h>

/* ---------- fswait ---------- */
int fswait3(int count, int * fds, int timeout, int * out) {
	struct pollfd pf[64];
	if (count > 64) count = 64;
	for (int i = 0; i < count; ++i) { pf[i].fd = fds[i]; pf[i].events = POLLIN; pf[i].revents = 0; }
	int r;
	do { r = poll(pf, count, timeout); } while (r < 0 && errno == EINTR);
	int first = count;
	for (int i = 0; i < count; ++i) {
		int ready = (r > 0) && (pf[i].revents & (POLLIN | POLLHUP | POLLERR));
		if (out) out[i] = ready;
		if (ready && first == count) first = i;
	}
	return first;
}
int fswait2(int count, int * fds, int timeout) { return fswait3(count, fds, timeout, NULL); }
int fswait(int count, int * fds) { return fswait3(count, fds, -1, NULL); }

/* ---------- sysfunc ---------- */
int sysfunc(int command, char ** args) {
	(void)args;
	switch (command) {
		case 3:  sync(); return 0;
		case 15: return (int)sysconf(_SC_NPROCESSORS_ONLN);
		default: return -1;
	}
}

/* ---------- shm ---------- */
#define SHM_MAX 4096
static struct { char name[200]; void * ptr; size_t size; } shm_tab[SHM_MAX];

static void shm_name(const char * path, char * out, size_t n) {
	snprintf(out, n, "/homura_");
	size_t l = strlen(out);
	for (const char * c = path; *c && l + 1 < n; ++c) out[l++] = (*c == '/') ? '_' : *c;
	out[l] = 0;
}

void * shm_obtain(const char * path, size_t * size) {
	char name[200]; shm_name(path, name, sizeof(name));
	int fd = shm_open(name, O_RDWR | O_CREAT, 0666);
	if (fd < 0) return NULL;
	struct stat st;
	fstat(fd, &st);
	size_t want = size ? *size : 0;
	if (st.st_size == 0 && want) { if (ftruncate(fd, want) < 0) { close(fd); return NULL; } st.st_size = want; }
	size_t real = st.st_size ? (size_t)st.st_size : want;
	void * p = mmap(NULL, real, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	if (p == MAP_FAILED) return NULL;
	if (size) *size = real;
	for (int i = 0; i < SHM_MAX; ++i) if (!shm_tab[i].ptr) { snprintf(shm_tab[i].name, 200, "%s", name); shm_tab[i].ptr = p; shm_tab[i].size = real; break; }
	return p;
}

int shm_release(const char * path) {
	char name[200]; shm_name(path, name, sizeof(name));
	for (int i = 0; i < SHM_MAX; ++i) if (shm_tab[i].ptr && !strcmp(shm_tab[i].name, name)) {
		munmap(shm_tab[i].ptr, shm_tab[i].size);
		shm_tab[i].ptr = NULL;
	}
	shm_unlink(name);
	return 0;
}

/* ---------- framebuffer ---------- */
#define IO_VID_WIDTH  0x5001
#define IO_VID_HEIGHT 0x5002
#define IO_VID_DEPTH  0x5003
#define IO_VID_ADDR   0x5004
#define IO_VID_SIGNAL 0x5005
#define IO_VID_SET    0x5006
#define IO_VID_STRIDE 0x5007
#define IO_VID_DRIVER 0x5008
#define IO_VID_REINIT 0x5009

static void * fb_map = NULL;
static size_t fb_len = 0;

/* Modo headless/teste: HOMURA_FB_FILE=/tmp/fb.raw [HOMURA_FB_SIZE=1280x720] */
static int fake_fd = -1, fake_w = 1024, fake_h = 768;
int homura_fb_open(const char * path, int flags) {
	const char * ff = getenv("HOMURA_FB_FILE");
	if (ff && *ff && !strcmp(path, "/dev/fb0")) {
		const char * sz = getenv("HOMURA_FB_SIZE");
		if (sz) sscanf(sz, "%dx%d", &fake_w, &fake_h);
		int fd = open(ff, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
		if (fd >= 0) { if (ftruncate(fd, (off_t)fake_w * fake_h * 4) < 0) {} fake_fd = fd; }
		return fd;
	}
	return open(path, flags);
}

int homura_fb_ioctl(int fd, unsigned long req, ...) {
	va_list ap; va_start(ap, req);
	void * arg = va_arg(ap, void *);
	va_end(ap);
	if (req < 0x5001 || req > 0x5009) return ioctl(fd, req, arg);
	struct fb_var_screeninfo v; struct fb_fix_screeninfo f;
	if (fd == fake_fd) {
		memset(&v, 0, sizeof(v)); memset(&f, 0, sizeof(f));
		v.xres = v.xres_virtual = fake_w; v.yres = v.yres_virtual = fake_h; v.bits_per_pixel = 32;
		f.line_length = fake_w * 4;
	} else {
		if (ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0) return -1;
		if (ioctl(fd, FBIOGET_FSCREENINFO, &f) < 0) return -1;
	}
	switch (req) {
		case IO_VID_WIDTH:  if (arg) *(uint32_t*)arg = v.xres; return 0;
		case IO_VID_HEIGHT: if (arg) *(uint32_t*)arg = v.yres; return 0;
		case IO_VID_DEPTH:  if (arg) *(uint32_t*)arg = v.bits_per_pixel; return 0;
		case IO_VID_STRIDE: if (arg) *(uint32_t*)arg = f.line_length; return 0;
		case IO_VID_ADDR: {
			size_t len = (size_t)f.line_length * v.yres_virtual;
			if (fb_map && len != fb_len) { munmap(fb_map, fb_len); fb_map = NULL; }
			if (!fb_map) {
				fb_map = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
				if (fb_map == MAP_FAILED) { fb_map = NULL; return -1; }
				fb_len = len;
			}
			if (arg) *(char**)arg = fb_map;
			return 0;
		}
		case IO_VID_SIGNAL: case IO_VID_REINIT: return 0;
		case IO_VID_DRIVER: if (arg) strcpy((char*)arg, "linux-fbdev"); return 0;
		case IO_VID_SET: return 0; /* mudança de modo: use a resolução do kernel (video=...) */
	}
	return -1;
}

/* ---------- diversos ---------- */
#include <sched.h>
#include <signal.h>
int syscall_yield(void) { return sched_yield(); }
extern char ** environ;
int _environ_size = 0;

static const struct { const char * n; int s; } sig_tab[] = {
	{"HUP",SIGHUP},{"INT",SIGINT},{"QUIT",SIGQUIT},{"ILL",SIGILL},{"TRAP",SIGTRAP},{"ABRT",SIGABRT},
	{"BUS",SIGBUS},{"FPE",SIGFPE},{"KILL",SIGKILL},{"USR1",SIGUSR1},{"SEGV",SIGSEGV},{"USR2",SIGUSR2},
	{"PIPE",SIGPIPE},{"ALRM",SIGALRM},{"TERM",SIGTERM},{"CHLD",SIGCHLD},{"CONT",SIGCONT},{"STOP",SIGSTOP},
	{"TSTP",SIGTSTP},{"TTIN",SIGTTIN},{"TTOU",SIGTTOU},{"URG",SIGURG},{"XCPU",SIGXCPU},{"XFSZ",SIGXFSZ},
	{"VTALRM",SIGVTALRM},{"PROF",SIGPROF},{"WINCH",SIGWINCH},{"IO",SIGIO},{"SYS",SIGSYS},{0,0}
};
int sig2str(int signum, char * str) {
	for (int i = 0; sig_tab[i].n; ++i) if (sig_tab[i].s == signum) { strcpy(str, sig_tab[i].n); return 0; }
	return -1;
}
int str2sig(const char * str, int * pnum) {
	if (!strncmp(str, "SIG", 3)) str += 3;
	for (int i = 0; sig_tab[i].n; ++i) if (!strcmp(sig_tab[i].n, str)) { *pnum = sig_tab[i].s; return 0; }
	return -1;
}
