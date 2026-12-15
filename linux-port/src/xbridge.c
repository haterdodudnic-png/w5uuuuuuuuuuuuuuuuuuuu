/**
 * xbridge - mostra um aplicativo X11 do Linux (Firefox, etc.) dentro de uma janela da SweetBliss UI.
 * Sobe um Xvfb privado + openbox, roda o comando nele, copia a imagem para a janela yutani
 * e injeta mouse/teclado via XTEST.
 *   uso: xbridge [-W largura] [-H altura] [-t título] [-i ícone] -- comando args...
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <getopt.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <X11/extensions/XTest.h>
#include <homura/yutani.h>
#include <homura/graphics.h>
#include <homura/decorations.h>
#include <homura/kbd.h>
#include <homura/menu.h>
#include <homura/text.h>

static yutani_t * yctx; static yutani_window_t * wina; static gfx_context_t * ctx;
static int off_x, off_y, win_w, win_h, scr_w = 1100, scr_h = 700;
static Display * dpy; static pid_t xpid = -1, wmpid = -1, apppid = -1;
static const char * title = "Aplicativo Linux";
static int shift_down = 0, prev_buttons = 0, utf_left = 0; static unsigned utf_cp = 0;

static void cleanup(void) {
	if (apppid > 0) kill(apppid, SIGTERM);
	if (wmpid > 0) kill(wmpid, SIGTERM);
	if (xpid > 0) kill(xpid, SIGTERM);
}
static void on_sig(int s) { cleanup(); _exit(0); }

static void fkey(KeySym ks, int down) {
	KeyCode kc = XKeysymToKeycode(dpy, ks);
	if (kc) XTestFakeKeyEvent(dpy, kc, down, 0);
}
/* digita um keysym, usando Shift se o mapa de teclas exigir; remapeia uma tecla livre para unicode */
static void type_keysym(KeySym ks) {
	KeyCode kc = XKeysymToKeycode(dpy, ks); int need_shift = 0;
	if (!kc) {
		kc = 250; KeySym m[2] = { ks, ks };
		XChangeKeyboardMapping(dpy, kc, 2, m, 1); XSync(dpy, False);
	} else need_shift = (XkbKeycodeToKeysym(dpy, kc, 0, 0) != ks);
	if (need_shift != shift_down) fkey(XK_Shift_L, need_shift);
	XTestFakeKeyEvent(dpy, kc, 1, 0); XTestFakeKeyEvent(dpy, kc, 0, 0);
	if (need_shift != shift_down) fkey(XK_Shift_L, !need_shift);
}
static KeySym special(unsigned c) {
	switch (c) {
		case 8: return XK_BackSpace; case 9: return XK_Tab; case 10: case 13: return XK_Return; case 27: return XK_Escape;
		case KEY_ARROW_UP: return XK_Up; case KEY_ARROW_DOWN: return XK_Down; case KEY_ARROW_LEFT: return XK_Left; case KEY_ARROW_RIGHT: return XK_Right;
		case KEY_PAGE_UP: return XK_Prior; case KEY_PAGE_DOWN: return XK_Next; case KEY_HOME: return XK_Home; case KEY_END: return XK_End;
		case KEY_DEL: return XK_Delete; case KEY_INSERT: return XK_Insert;
		case KEY_LEFT_CTRL: return XK_Control_L; case KEY_RIGHT_CTRL: return XK_Control_R;
		case KEY_LEFT_ALT: return XK_Alt_L; case KEY_RIGHT_ALT: return XK_Alt_R;
		case KEY_LEFT_SUPER: return XK_Super_L; case KEY_RIGHT_SUPER: return XK_Super_R;
		case KEY_LEFT_SHIFT: return XK_Shift_L; case KEY_RIGHT_SHIFT: return XK_Shift_R;
	}
	if (c >= KEY_F1 && c <= KEY_F12) return XK_F1 + (c - KEY_F1);
	return 0;
}
static void handle_key(struct yutani_msg_key_event * ke) {
	key_event_t * e = &ke->event; int down = (e->action == KEY_ACTION_DOWN);
	KeySym sp = special(e->keycode);
	if (sp) {
		if (sp == XK_Shift_L || sp == XK_Shift_R) { shift_down = down; }
		fkey(sp, down); XFlush(dpy); return;
	}
	if (!down) return;
	int ctrlalt = e->modifiers & (KEY_MOD_LEFT_CTRL | KEY_MOD_RIGHT_CTRL | KEY_MOD_LEFT_ALT | KEY_MOD_RIGHT_ALT);
	if (ctrlalt && e->keycode > 32 && e->keycode < 127) {
		KeySym ks = e->keycode; if (ks >= 'A' && ks <= 'Z') ks += 32;
		KeyCode kc = XKeysymToKeycode(dpy, ks);
		if (kc) { XTestFakeKeyEvent(dpy, kc, 1, 0); XTestFakeKeyEvent(dpy, kc, 0, 0); }
	} else if (e->key) {
		unsigned c = e->key;
		if (c < 0x80) type_keysym(c == 32 ? XK_space : c);
		else { /* UTF-8 em bytes separados */
			if ((c & 0xE0) == 0xC0) { utf_cp = c & 0x1F; utf_left = 1; }
			else if ((c & 0xF0) == 0xE0) { utf_cp = c & 0x0F; utf_left = 2; }
			else if ((c & 0xF8) == 0xF0) { utf_cp = c & 0x07; utf_left = 3; }
			else if (utf_left) { utf_cp = (utf_cp << 6) | (c & 0x3F); if (!--utf_left) type_keysym(utf_cp < 0x100 ? utf_cp : 0x1000000 + utf_cp); }
		}
	}
	XFlush(dpy);
}
static void handle_mouse(struct yutani_msg_window_mouse_event * me) {
	int x = me->new_x - off_x, y = me->new_y - off_y;
	if (x < 0 || y < 0 || x >= win_w || y >= win_h) return;
	XTestFakeMotionEvent(dpy, -1, x, y, 0);
	static const int bits[3][2] = {{YUTANI_MOUSE_BUTTON_LEFT,1},{YUTANI_MOUSE_BUTTON_MIDDLE,2},{YUTANI_MOUSE_BUTTON_RIGHT,3}};
	for (int i = 0; i < 3; ++i) {
		int now = !!(me->buttons & bits[i][0]), was = !!(prev_buttons & bits[i][0]);
		if (now != was) XTestFakeButtonEvent(dpy, bits[i][1], now, 0);
	}
	prev_buttons = me->buttons & 7;
	if (me->buttons & YUTANI_MOUSE_SCROLL_UP)   { XTestFakeButtonEvent(dpy, 4, 1, 0); XTestFakeButtonEvent(dpy, 4, 0, 0); }
	if (me->buttons & YUTANI_MOUSE_SCROLL_DOWN) { XTestFakeButtonEvent(dpy, 5, 1, 0); XTestFakeButtonEvent(dpy, 5, 0, 0); }
	XFlush(dpy);
}
static void redraw_borders(void) { render_decorations(wina, ctx, (char *)title); }

static void grab_frame(void) {
	XImage * im = XGetImage(dpy, DefaultRootWindow(dpy), 0, 0, scr_w, scr_h, AllPlanes, ZPixmap);
	if (!im) { static int once; if (!once++) fprintf(stderr, "xbridge: XGetImage falhou\n"); return; }
	static int fr; if (getenv("XBRIDGE_DEBUG") && !(fr++ % 60)) fprintf(stderr, "xbridge: frame %d px0=%08x depth=%d bpp=%d\n", fr, ((uint32_t*)im->data)[scr_w*10+10], im->depth, im->bits_per_pixel);
	int w = win_w < scr_w ? win_w : scr_w, h = win_h < scr_h ? win_h : scr_h;
	for (int y = 0; y < h; ++y) {
		uint32_t * src = (uint32_t *)(im->data + y * im->bytes_per_line);
		uint32_t * dst = (uint32_t *)(ctx->backbuffer + (y + off_y) * ctx->stride) + off_x;
		for (int x = 0; x < w; ++x) dst[x] = 0xFF000000 | src[x];
	}
	XDestroyImage(im);
	flip(ctx); yutani_flip(yctx, wina);
}
static void resize_finish(int w, int h) {
	yutani_window_resize_accept(yctx, wina, w, h); reinit_graphics_yutani(ctx, wina);
	struct decor_bounds b; decor_get_bounds(wina, &b);
	win_w = w - b.width; win_h = h - b.height; off_x = b.left_width; off_y = b.top_height;
	redraw_borders(); grab_frame(); yutani_window_resize_done(yctx, wina);
}
static pid_t spawn(char * const argv[], int quiet) {
	pid_t p = fork();
	if (!p) { if (quiet) { freopen("/dev/null", "w", stdout); freopen("/dev/null", "w", stderr); } setpgid(0, 0); execvp(argv[0], argv); _exit(127); }
	return p;
}

int main(int argc, char ** argv) {
	const char * icon = "applications-other"; int c;
	while ((c = getopt(argc, argv, "+W:H:t:i:")) != -1) switch (c) {
		case 'W': scr_w = atoi(optarg); break; case 'H': scr_h = atoi(optarg); break;
		case 't': title = optarg; break; case 'i': icon = optarg; break;
	}
	if (optind >= argc) { fprintf(stderr, "uso: %s [-W l] [-H a] [-t título] -- comando...\n", argv[0]); return 1; }
	yctx = yutani_init(); if (!yctx) { fprintf(stderr, "xbridge: sem compositor\n"); return 1; }
	signal(SIGTERM, on_sig); signal(SIGINT, on_sig); atexit(cleanup);
	/* display livre */
	int dn = 20; char sock[64];
	for (; dn < 200; ++dn) { snprintf(sock, 64, "/tmp/.X11-unix/X%d", dn); if (access(sock, F_OK)) break; }
	char dname[16], geo[64]; snprintf(dname, 16, ":%d", dn); snprintf(geo, 64, "%dx%dx24", scr_w, scr_h);
	char * xa[] = {"Xvfb", dname, "-screen", "0", geo, "-nolisten", "tcp", "-ac", NULL};
	xpid = spawn(xa, 1);
	for (int i = 0; i < 100 && access(sock, F_OK); ++i) usleep(50000);
	setenv("DISPLAY", dname, 1);
	for (int i = 0; i < 60 && !(dpy = XOpenDisplay(dname)); ++i) usleep(50000);
	if (!dpy) { fprintf(stderr, "xbridge: Xvfb não iniciou\n"); return 1; }
	char * wm[] = {"openbox", "--config-file", "/usr/lib/homura/openbox-rc.xml", NULL};
	if (access(wm[2], R_OK)) wm[1] = NULL;
	wmpid = spawn(wm, 1);
	apppid = spawn(&argv[optind], 0);

	init_decorations();
	struct decor_bounds b; decor_get_bounds(NULL, &b);
	wina = yutani_window_create(yctx, scr_w + b.width, scr_h + b.height);
	yutani_window_move(yctx, wina, 120, 60);
	decor_get_bounds(wina, &b);
	off_x = b.left_width; off_y = b.top_height; win_w = wina->width - b.width; win_h = wina->height - b.height;
	ctx = init_graphics_yutani_double_buffer(wina);
	yutani_window_advertise_icon(yctx, wina, (char *)title, (char *)icon);
	redraw_borders();

	int running = 1; struct timespec ts;
	while (running) {
		yutani_msg_t * m = yutani_poll_async(yctx);
		while (m) {
			menu_process_event(yctx, m);
			switch (m->type) {
				case YUTANI_MSG_KEY_EVENT: handle_key((void *)m->data); break;
				case YUTANI_MSG_WINDOW_FOCUS_CHANGE: {
					struct yutani_msg_window_focus_change * wf = (void *)m->data;
					yutani_window_t * w = hashmap_get(yctx->windows, (void *)(uintptr_t)wf->wid);
					if (w == wina) { w->focused = wf->focused; redraw_borders(); }
				} break;
				case YUTANI_MSG_WINDOW_CLOSE: case YUTANI_MSG_SESSION_END: running = 0; break;
				case YUTANI_MSG_RESIZE_OFFER: {
					struct yutani_msg_window_resize * wr = (void *)m->data;
					if (wr->wid == wina->wid) resize_finish(wr->width, wr->height);
				} break;
				case YUTANI_MSG_WINDOW_MOUSE_EVENT: {
					struct yutani_msg_window_mouse_event * me = (void *)m->data;
					switch (decor_handle_event(yctx, m)) {
						case DECOR_CLOSE: running = 0; break;
						case DECOR_RIGHT: decor_show_default_menu(wina, wina->x + me->new_x, wina->y + me->new_y); break;
					}
					if (me->wid == wina->wid) handle_mouse(me);
				} break;
			}
			free(m); m = yutani_poll_async(yctx);
		}
		int st; if (waitpid(apppid, &st, WNOHANG) == apppid) break;
		grab_frame();
		ts.tv_sec = 0; ts.tv_nsec = 33000000; nanosleep(&ts, NULL);
	}
	yutani_close(yctx, wina);
	return 0;
}
