/**
 * pex (Packet EXchange) para Linux.
 * Servidor: socket AF_UNIX SOCK_SEQPACKET em $HOMURA_PEX_DIR (padrão /run/homura/pex).
 * O "fd" do servidor é um epoll, então continua utilizável em poll()/fswait.
 * Cada cliente recebe um id único; fechar a conexão gera um pacote de tamanho 0.
 */
#define _GNU_SOURCE
#include <alloca.h>
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/epoll.h>
#include <homura/pex.h>

typedef struct pconn { uintptr_t id; int fd; struct pconn * next; } pconn_t;
typedef struct pserver { int epfd; int lfd; uintptr_t nextid; pconn_t * conns; struct pserver * next; } pserver_t;
static pserver_t * servers = NULL;

static const char * pexdir(void) {
	const char * d = getenv("HOMURA_PEX_DIR");
	return (d && *d) ? d : "/run/homura/pex";
}
static int mkpath(const char * name, struct sockaddr_un * a) {
	memset(a, 0, sizeof(*a));
	a->sun_family = AF_UNIX;
	if (snprintf(a->sun_path, sizeof(a->sun_path), "%s/%s", pexdir(), name) >= (int)sizeof(a->sun_path)) return -1;
	return 0;
}
static pserver_t * find_server(FILE * sock) {
	int fd = fileno(sock);
	for (pserver_t * s = servers; s; s = s->next) if (s->epfd == fd) return s;
	return NULL;
}
static pconn_t * find_conn(pserver_t * s, uintptr_t id) {
	for (pconn_t * c = s->conns; c; c = c->next) if (c->id == id) return c;
	return NULL;
}
static void drop_conn(pserver_t * s, pconn_t * c) {
	epoll_ctl(s->epfd, EPOLL_CTL_DEL, c->fd, NULL);
	close(c->fd);
	for (pconn_t ** p = &s->conns; *p; p = &(*p)->next) if (*p == c) { *p = c->next; break; }
	free(c);
}

FILE * pex_bind(char * target) {
	struct sockaddr_un a;
	if (strlen(target) > 80 || mkpath(target, &a)) return NULL;
	mkdir("/run/homura", 0755); mkdir(pexdir(), 0777);
	int lfd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
	if (lfd < 0) return NULL;
	if (bind(lfd, (struct sockaddr *)&a, sizeof(a)) < 0) {
		if (errno == EADDRINUSE) {
			int t = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
			int alive = (connect(t, (struct sockaddr *)&a, sizeof(a)) == 0);
			close(t);
			if (alive) { close(lfd); return NULL; }
			unlink(a.sun_path);
			if (bind(lfd, (struct sockaddr *)&a, sizeof(a)) < 0) { close(lfd); return NULL; }
		} else { close(lfd); return NULL; }
	}
	chmod(a.sun_path, 0777);
	if (listen(lfd, 64) < 0) { close(lfd); return NULL; }
	pserver_t * s = calloc(1, sizeof(*s));
	s->lfd = lfd; s->nextid = 1;
	s->epfd = epoll_create1(EPOLL_CLOEXEC);
	struct epoll_event ev = { .events = EPOLLIN, .data.ptr = NULL };
	epoll_ctl(s->epfd, EPOLL_CTL_ADD, lfd, &ev);
	s->next = servers; servers = s;
	FILE * out = fdopen(dup(s->epfd), "a+"); /* só para termos um FILE*; trocamos o fd abaixo */
	if (out) { close(fileno(out)); }
	/* FILE* "de fachada" cujo fileno é o próprio epoll */
	out = fdopen(s->epfd, "a+");
	if (out) setbuf(out, NULL);
	return out;
}

FILE * pex_connect(char * target) {
	struct sockaddr_un a;
	if (strlen(target) > 80 || mkpath(target, &a)) return NULL;
	int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
	if (fd < 0) return NULL;
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) < 0) { close(fd); return NULL; }
	int sz = 1 << 20;
	setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sz, sizeof(sz));
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &sz, sizeof(sz));
	FILE * out = fdopen(fd, "r+");
	if (out) setbuf(out, NULL);
	return out;
}

/* servidor -> cliente(s) */
size_t pex_send(FILE * sock, uintptr_t rcpt, size_t size, char * blob) {
	assert(size <= MAX_PACKET_SIZE);
	pserver_t * s = find_server(sock);
	if (!s) return write(fileno(sock), blob, size);
	size_t out = 0;
	if (rcpt == 0) {
		for (pconn_t * c = s->conns; c; c = c->next) {
			ssize_t r = send(c->fd, blob, size, MSG_DONTWAIT | MSG_NOSIGNAL);
			if (r > 0) out = r;
		}
		return out;
	}
	pconn_t * c = find_conn(s, rcpt);
	if (!c) return 0;
	ssize_t r = send(c->fd, blob, size, MSG_DONTWAIT | MSG_NOSIGNAL);
	return r > 0 ? (size_t)r : 0;
}

size_t pex_broadcast(FILE * sock, size_t size, char * blob) { return pex_send(sock, 0, size, blob); }

/* lê o próximo pacote de qualquer cliente (bloqueia se nada estiver pronto) */
size_t pex_listen(FILE * sock, pex_packet_t * packet) {
	pserver_t * s = find_server(sock);
	if (!s) return read(fileno(sock), packet, PACKET_SIZE);
	for (;;) {
		struct epoll_event ev;
		int n = epoll_wait(s->epfd, &ev, 1, -1);
		if (n < 0) { if (errno == EINTR) continue; return 0; }
		if (n == 0) continue;
		if (ev.data.ptr == NULL) {
			int cfd = accept4(s->lfd, NULL, NULL, SOCK_CLOEXEC);
			if (cfd < 0) continue;
			pconn_t * c = calloc(1, sizeof(*c));
			c->fd = cfd; c->id = s->nextid++;
			c->next = s->conns; s->conns = c;
			struct epoll_event ce = { .events = EPOLLIN, .data.ptr = c };
			epoll_ctl(s->epfd, EPOLL_CTL_ADD, cfd, &ce);
			continue;
		}
		pconn_t * c = ev.data.ptr;
		ssize_t r = recv(c->fd, packet->data, MAX_PACKET_SIZE, 0);
		packet->source = c->id;
		if (r <= 0) { /* desconexão => pacote vazio */
			packet->size = 0;
			drop_conn(s, c);
			return sizeof(pex_packet_t);
		}
		packet->size = r;
		return sizeof(pex_packet_t) + r;
	}
}

/* cliente -> servidor */
size_t pex_reply(FILE * sock, size_t size, char * blob) {
	ssize_t r = send(fileno(sock), blob, size, MSG_NOSIGNAL);
	return r < 0 ? 0 : (size_t)r;
}

size_t pex_recv(FILE * sock, char * blob) {
	memset(blob, 0, MAX_PACKET_SIZE);
	ssize_t r = recv(fileno(sock), blob, MAX_PACKET_SIZE, 0);
	return r < 0 ? 0 : (size_t)r;
}

size_t pex_query(FILE * sock) {
	int n = 0;
	if (ioctl(fileno(sock), FIONREAD, &n) < 0) return 0;
	return n > 0 ? (size_t)n : 0;
}
