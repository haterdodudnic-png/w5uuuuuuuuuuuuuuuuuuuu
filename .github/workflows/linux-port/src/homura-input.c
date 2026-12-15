/**
 * homura-input: lê dispositivos evdev do Linux e alimenta o compositor
 * pelos mesmos caminhos do HomuraOS nativo:
 *   /dev/kbd       -> scancodes set 1 (inclui prefixo 0xE0)
 *   /dev/mouse     -> mouse_device_packet_t (relativo)
 *   /dev/absmouse  -> mouse_device_packet_t (absoluto 0..0xFFFF, tablets/VMs)
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <poll.h>
#include <sys/stat.h>
#include <linux/input.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <signal.h>
static int scr_w = 1024, scr_h = 768;

typedef struct { uint32_t magic; int32_t x_difference; int32_t y_difference; uint32_t buttons; } pkt_t;
#define MOUSE_MAGIC 0xFEED1234
#define BIT(a,n) ((a)[(n)/8] & (1 << ((n)%8)))

static int kfd = -1, mfd = -1, afd = -1;

/* Teclas estendidas (prefixo E0) -> código set1 */
static int ext_code(int k) {
	switch (k) {
		case KEY_KPENTER: return 0x1C; case KEY_RIGHTCTRL: return 0x1D; case KEY_KPSLASH: return 0x35;
		case KEY_SYSRQ: return 0x37; case KEY_RIGHTALT: return 0x38; case KEY_HOME: return 0x47;
		case KEY_UP: return 0x48; case KEY_PAGEUP: return 0x49; case KEY_LEFT: return 0x4B;
		case KEY_RIGHT: return 0x4D; case KEY_END: return 0x4F; case KEY_DOWN: return 0x50;
		case KEY_PAGEDOWN: return 0x51; case KEY_INSERT: return 0x52; case KEY_DELETE: return 0x53;
		case KEY_LEFTMETA: return 0x5B; case KEY_RIGHTMETA: return 0x5C; case KEY_COMPOSE: return 0x5D;
	}
	return 0;
}

static void send_key(int code, int value) {
	if (value == 2) value = 1; /* autorepeat do kernel: reenvia como "down" */
	unsigned char buf[2]; int n = 0;
	int e = ext_code(code);
	if (e) { buf[n++] = 0xE0; buf[n++] = e | (value ? 0 : 0x80); }
	else if (code >= 1 && code <= 88) buf[n++] = code | (value ? 0 : 0x80);
	else if (code == KEY_102ND) buf[n++] = 0x56 | (value ? 0 : 0x80);
	else if (code == KEY_RO) buf[n++] = 0x73 | (value ? 0 : 0x80); /* tecla "/ ?" do ABNT2 */
	else return;
	if (kfd >= 0) write(kfd, buf, n);
}

static void send_pkt(int fd, int x, int y, uint32_t b) {
	pkt_t p = { MOUSE_MAGIC, x, y, b };
	if (fd >= 0) write(fd, &p, sizeof(p));
}

typedef struct { int fd; int abs; int minx, maxx, miny, maxy; int ax, ay; uint32_t buttons; int dx, dy, wheel; } dev_t_;

static int open_fifo(const char * path) {
	unlink(path);
	if (mkfifo(path, 0666) < 0) return -1;
	chmod(path, 0666);
	return open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC); /* RDWR: nunca bloqueia nem dá SIGPIPE */
}

int main(void) {
	signal(SIGHUP, SIG_IGN);
	{ int f = open("/dev/fb0", O_RDONLY); if (f >= 0) { struct fb_var_screeninfo v; if (!ioctl(f, FBIOGET_VSCREENINFO, &v)) { scr_w = v.xres; scr_h = v.yres; } close(f); } }
	kfd = open_fifo("/dev/kbd");
	mfd = open_fifo("/dev/mouse");
	afd = open_fifo("/dev/absmouse");
	dev_t_ devs[32]; struct pollfd pf[32]; int nd = 0;
	DIR * d = opendir("/dev/input");
	if (!d) { perror("/dev/input"); return 1; }
	struct dirent * e;
	while ((e = readdir(d)) && nd < 32) {
		if (strncmp(e->d_name, "event", 5)) continue;
		char path[300]; snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
		int fd = open(path, O_RDONLY | O_CLOEXEC);
		if (fd < 0) continue;
		unsigned char ev[EV_MAX/8+1] = {0}, key[KEY_MAX/8+1] = {0}, rel[REL_MAX/8+1] = {0}, abs_[ABS_MAX/8+1] = {0};
		ioctl(fd, EVIOCGBIT(0, sizeof(ev)), ev);
		ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key)), key);
		ioctl(fd, EVIOCGBIT(EV_REL, sizeof(rel)), rel);
		ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs_)), abs_);
		int is_kbd = BIT(ev, EV_KEY) && BIT(key, KEY_A) && BIT(key, KEY_ENTER);
		int is_rel = BIT(ev, EV_REL) && BIT(rel, REL_X) && BIT(rel, REL_Y);
		int is_abs = BIT(ev, EV_ABS) && BIT(abs_, ABS_X) && BIT(abs_, ABS_Y) && BIT(key, BTN_LEFT);
		if (!is_kbd && !is_rel && !is_abs) { close(fd); continue; }
		dev_t_ * dv = &devs[nd]; memset(dv, 0, sizeof(*dv));
		dv->fd = fd; dv->abs = is_abs && !is_rel;
		if (is_kbd) ioctl(fd, EVIOCGRAB, 0);
		if (dv->abs) {
			struct input_absinfo ai;
			ioctl(fd, EVIOCGABS(ABS_X), &ai); dv->minx = ai.minimum; dv->maxx = ai.maximum;
			ioctl(fd, EVIOCGABS(ABS_Y), &ai); dv->miny = ai.minimum; dv->maxy = ai.maximum;
		}
		pf[nd].fd = fd; pf[nd].events = POLLIN; nd++;
	}
	closedir(d);
	if (!nd) { fprintf(stderr, "homura-input: nenhum dispositivo de entrada\n"); }
	for (;;) {
		if (poll(pf, nd, -1) < 0) { if (errno == EINTR) continue; break; }
		for (int i = 0; i < nd; ++i) {
			if (!(pf[i].revents & POLLIN)) continue;
			struct input_event ie;
			while (read(devs[i].fd, &ie, sizeof(ie)) == sizeof(ie)) {
				dev_t_ * dv = &devs[i];
				if (ie.type == EV_KEY) {
					if (ie.code >= BTN_MOUSE && ie.code <= BTN_TASK || ie.code == BTN_TOUCH) {
						uint32_t bit = (ie.code == BTN_LEFT || ie.code == BTN_TOUCH) ? 1 : ie.code == BTN_RIGHT ? 2 : ie.code == BTN_MIDDLE ? 4 : 0;
						if (ie.value) dv->buttons |= bit; else dv->buttons &= ~bit;
						if (dv->abs) send_pkt(afd, dv->ax, dv->ay, dv->buttons);
						else send_pkt(mfd, 0, 0, dv->buttons);
					} else send_key(ie.code, ie.value);
				} else if (ie.type == EV_REL) {
					if (ie.code == REL_X) dv->dx += ie.value;
					else if (ie.code == REL_Y) dv->dy += ie.value;
					else if (ie.code == REL_WHEEL) dv->wheel += ie.value;
				} else if (ie.type == EV_ABS) {
					if (ie.code == ABS_X && dv->maxx > dv->minx) dv->ax = (int)((long)(ie.value - dv->minx) * scr_w / (dv->maxx - dv->minx));
					if (ie.code == ABS_Y && dv->maxy > dv->miny) dv->ay = (int)((long)(ie.value - dv->miny) * scr_h / (dv->maxy - dv->miny));
				} else if (ie.type == EV_SYN && ie.code == SYN_REPORT) {
					if (dv->abs) send_pkt(afd, dv->ax, dv->ay, dv->buttons);
					else if (dv->dx || dv->dy || dv->wheel) {
						uint32_t b = dv->buttons;
						if (dv->wheel > 0) b |= 0x10; else if (dv->wheel < 0) b |= 0x20;
						send_pkt(mfd, dv->dx, -dv->dy, b); /* no Homura y positivo = cima */
						dv->dx = dv->dy = dv->wheel = 0;
					}
				}
			}
		}
	}
	return 0;
}
