// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Thin Mach-O callers of kqueue, named semaphores, termios, sendfile, connect,
// connectx and the name resolvers; the host test builds the Darwin structs and checks the results.

typedef long off_t;
typedef unsigned long size_t;
struct kevent;
struct timespec;
struct termios;
struct sf_hdtr;
struct sa_endpoints;
struct iovec;
struct addrinfo;

int* __error(void);
int close(int);
int kqueue(void);
int kevent(int, const struct kevent*, int, struct kevent*, int, const struct timespec*);
void* sem_open(const char*, int, ...);
int sem_close(void*);
int sem_post(void*);
int sem_wait(void*);
int sem_unlink(const char*);
int shm_open(const char*, int, ...);
int shm_unlink(const char*);
int tcgetattr(int, struct termios*);
int tcsetattr(int, int, const struct termios*);
void cfmakeraw(struct termios*);
int sendfile(int, int, off_t, off_t*, struct sf_hdtr*, int);
int connect(int, const void*, unsigned);
int getaddrinfo(const char*, const char*, const struct addrinfo*, struct addrinfo**);
void freeaddrinfo(struct addrinfo*);
void* gethostbyname(const char*);
int connectx(int, const struct sa_endpoints*, unsigned, unsigned, const struct iovec*, unsigned, size_t*, unsigned*);

int probe_errno(void) { return *__error(); }
int probe_close(int fd) { return close(fd); }
extern int fcntl(int fd, int command, ...);
int probe_copy_fd(int fd) { return fcntl(fd, 67 /* F_DUPFD_CLOEXEC */, 3); }
int probe_kqueue(void) { return kqueue(); }
int probe_kevent(int kq, const struct kevent* changes, int nchanges, struct kevent* events, int nevents,
                 const struct timespec* timeout) {
    return kevent(kq, changes, nchanges, events, nevents, timeout);
}

void* probe_sem_create(const char* name, int oflag, unsigned mode, unsigned value) {
    return sem_open(name, oflag, mode, value);
}
void* probe_sem_open(const char* name) { return sem_open(name, 0); }
int probe_sem_close(void* sem) { return sem_close(sem); }
int probe_sem_post(void* sem) { return sem_post(sem); }
int probe_sem_wait(void* sem) { return sem_wait(sem); }
int probe_sem_unlink(const char* name) { return sem_unlink(name); }
int probe_shm_open(const char* name, int oflag, unsigned mode) { return shm_open(name, oflag, mode); }
int probe_shm_unlink(const char* name) { return shm_unlink(name); }

int probe_tcgetattr(int fd, struct termios* t) { return tcgetattr(fd, t); }
int probe_tcsetattr(int fd, int action, const struct termios* t) { return tcsetattr(fd, action, t); }
void probe_cfmakeraw(struct termios* t) { cfmakeraw(t); }

int probe_sendfile(int fd, int s, off_t offset, off_t* len, struct sf_hdtr* hdtr) {
    return sendfile(fd, s, offset, len, hdtr, 0);
}

int probe_connect(int s, const void* address, unsigned length) { return connect(s, address, length); }

int probe_getaddrinfo(const char* node) {
    struct addrinfo* list = 0;
    const int status = getaddrinfo(node, 0, 0, &list);
    if (status == 0) freeaddrinfo(list);
    return status;
}
int probe_gethostbyname(const char* name) { return gethostbyname(name) != 0; }

int probe_connectx(int s, const struct sa_endpoints* endpoints, unsigned associd, unsigned flags,
                   const struct iovec* iov, unsigned iovcnt, size_t* len, unsigned* connid) {
    return connectx(s, endpoints, associd, flags, iov, iovcnt, len, connid);
}

int main(void) { return 0; }
