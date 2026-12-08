// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Mach-O program using Darwin file APIs with macOS constants and layouts.
// Each probe returns 0 on success or the number of the first failed check.

typedef unsigned long size_t;
typedef long ssize_t;
typedef long long off_t;
typedef unsigned long long uint64_t;
typedef unsigned int uint32_t;
typedef unsigned short uint16_t;

struct timespec {
    long tv_sec;
    long tv_nsec;
};
struct timeval {
    long tv_sec;
    int tv_usec;
    int padding;
};
struct stat {
    int st_dev;
    uint16_t st_mode;
    uint16_t st_nlink;
    uint64_t st_ino;
    uint32_t st_uid;
    uint32_t st_gid;
    int st_rdev;
    struct timespec st_atimespec, st_mtimespec, st_ctimespec, st_birthtimespec;
    off_t st_size;
    long long st_blocks;
    int st_blksize;
    uint32_t st_flags, st_gen;
    int st_lspare;
    long long st_qspare[2];
};
struct statfs {
    uint32_t f_bsize;
    int f_iosize;
    uint64_t f_blocks, f_bfree, f_bavail, f_files, f_ffree;
    int f_fsid[2];
    uint32_t f_owner, f_type, f_flags, f_fssubtype;
    char f_fstypename[16];
    char f_mntonname[1024];
    char f_mntfromname[1024];
    uint32_t f_flags_ext;
    uint32_t f_reserved[7];
};
struct dirent {
    uint64_t d_ino;
    uint64_t d_seekoff;
    uint16_t d_reclen;
    uint16_t d_namlen;
    unsigned char d_type;
    char d_name[1024];
};
struct flock {
    off_t l_start;
    off_t l_len;
    int l_pid;
    short l_type;
    short l_whence;
};
struct pollfd {
    int fd;
    short events;
    short revents;
};
typedef struct DIR DIR;

#define O_WRONLY 0x1
#define O_RDWR 0x2
#define O_NONBLOCK 0x4
#define O_CREAT 0x200
#define O_TRUNC 0x400
#define O_EXCL 0x800
#define O_EXLOCK 0x20
#define O_CLOEXEC 0x1000000
#define F_GETFD 1
#define F_GETFL 3
#define F_SETFL 4
#define F_SETLK 8
#define F_GETPATH 50
#define F_FULLFSYNC 51
#define F_WRLCK 3
#define SEEK_END 2
#define POLLIN 0x1
#define POLLOUT 0x4
#define MAP_PRIVATE 0x2
#define MAP_ANON 0x1000
#define MADV_DONTNEED 4
#define MNT_LOCAL 0x1000
#define DT_REG 8

int* __error(void);
int open(const char*, int, ...);
int close(int);
ssize_t write(int, const void*, size_t);
ssize_t read(int, void*, size_t);
off_t lseek(int, off_t, int);
int fcntl(int, int, ...);
int stat(const char*, struct stat*) __asm("_stat$INODE64");
int fstat(int, struct stat*) __asm("_fstat$INODE64");
int statfs(const char*, struct statfs*) __asm("_statfs$INODE64");
int fstatfs(int, struct statfs*) __asm("_fstatfs$INODE64");
int removexattr(const char*, const char*, int);
DIR* opendir(const char*) __asm("_opendir$INODE64");
struct dirent* readdir(DIR*) __asm("_readdir$INODE64");
int closedir(DIR*);
int scandir(const char*, struct dirent***, int (*)(const struct dirent*),
            int (*)(const struct dirent**, const struct dirent**)) __asm("_scandir$INODE64");
char* realpath(const char*, char*) __asm("_realpath$DARWIN_EXTSN");
int utimes(const char*, const struct timeval*);
int pipe(int[2]);
int poll(struct pollfd*, unsigned, int);
// The same entry with a 64-bit count, to put junk in the register's high half.
int poll_wide(struct pollfd*, unsigned long, int) __asm("_poll");
void* mmap(void*, size_t, int, int, int, off_t);
int munmap(void*, size_t);
int madvise(void*, size_t, int);
ssize_t getxattr(const char*, const char*, void*, size_t, uint32_t, int);
int setxattr(const char*, const char*, const void*, size_t, uint32_t, int);
int unlink(const char*);
int mkdir(const char*, unsigned short);
int strcmp(const char*, const char*);
size_t strlen(const char*);
size_t strlcpy(char*, const char*, size_t);
size_t strlcat(char*, const char*, size_t);
void free(void*);

static void join(char* out, const char* dir, const char* name) {
    strlcpy(out, dir, 1024);
    strlcat(out, "/", 1024);
    strlcat(out, name, 1024);
}

static int create(const char* path, const char* text) {
    int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) return -1;
    write(fd, text, strlen(text));
    return close(fd);
}

int probe_open_and_fcntl(const char* dir) {
    char path[1024];
    join(path, dir, "a.txt");
    int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return 1;
    if (write(fd, "nightcap", 8) != 8) return 2;
    if (fcntl(fd, F_GETFD) != 1) return 3;
    if ((fcntl(fd, F_GETFL) & 3) != O_WRONLY) return 4;
    if (fcntl(fd, F_SETFL, O_NONBLOCK) != 0 || !(fcntl(fd, F_GETFL) & O_NONBLOCK)) return 5;
    struct flock lock = {0, 0, 0, F_WRLCK, 0};
    if (fcntl(fd, F_SETLK, &lock) != 0) return 6;
    struct flock bad_type = {0, 0, 0, 7, 0};
    if (fcntl(fd, F_SETLK, &bad_type) != -1 || *__error() != 22) return 15;
    char where[1024];
    if (fcntl(fd, F_GETPATH, where) != 0) return 7;
    char expected[1024];
    if (!realpath(path, expected) || strcmp(where, expected) != 0) return 8;
    if (fcntl(fd, F_FULLFSYNC) != 0) return 9;
    if (fcntl(fd, 9999) != -1 || *__error() != 22) return 10;
    close(fd);

    if (open(path, O_CREAT | O_EXCL | O_WRONLY, 0644) != -1 || *__error() != 17) return 11;
    char missing[1024];
    join(missing, dir, "missing");
    if (open(missing, O_RDWR) != -1 || *__error() != 2) return 12;
    fd = open(path, O_RDWR | O_EXLOCK);
    if (fd < 0) return 13;
    if (lseek(fd, 0, SEEK_END) != 8) return 14;
    close(fd);
    return 0;
}

int probe_stat(const char* dir) {
    char path[1024];
    join(path, dir, "stat.txt");
    if (create(path, "nightcap") != 0) return 9;
    struct timeval times[2] = {{1000000000, 5, 0x7fffffff}, {1000000000, 5, 0x7fffffff}};
    if (utimes(path, times) != 0) return 1;
    struct stat st;
    if (stat(path, &st) != 0) return 2;
    if (st.st_size != 8 || (st.st_mode & 0170000) != 0100000 || (st.st_mode & 0777) != 0644) return 3;
    if (st.st_mtimespec.tv_sec != 1000000000 || st.st_mtimespec.tv_nsec != 5000) return 4;
    if (st.st_nlink != 1 || st.st_ino == 0 || st.st_blksize <= 0) return 5;
    int fd = open(path, 0);
    struct stat by_fd;
    if (fstat(fd, &by_fd) != 0 || by_fd.st_ino != st.st_ino || by_fd.st_dev != st.st_dev) return 6;
    // The kernel reports a null result buffer as a bad address.
    if (fstat(fd, 0) != -1 || *__error() != 14) return 10;
    if (fstatfs(fd, 0) != -1 || *__error() != 14) return 11;
    close(fd);
    if (stat("/nonexistent/nightcap", &st) != -1 || *__error() != 2) return 7;
    struct statfs fs;
    if (statfs(dir, &fs) != 0 || fs.f_bsize == 0 || fs.f_blocks == 0 || fs.f_fstypename[0] == 0) return 8;
    return 0;
}

static int by_name(const struct dirent** a, const struct dirent** b) { return strcmp((*a)->d_name, (*b)->d_name); }

int probe_directory(const char* parent) {
    char dir[1024];
    char path[1024];
    join(dir, parent, "listing");
    if (mkdir(dir, 0755) != 0) return 6;
    join(path, dir, "b.txt");
    create(path, "");
    join(path, dir, "a.txt");
    create(path, "");
    DIR* d = opendir(dir);
    if (!d) return 1;
    int regular = 0;
    for (struct dirent* e; (e = readdir(d));) {
        if (e->d_namlen != strlen(e->d_name)) return 2;
        if (e->d_type == DT_REG) ++regular;
    }
    closedir(d);
    if (regular != 2) return 3;
    struct dirent** list = 0;
    int count = scandir(dir, &list, 0, by_name);
    if (count != 4) return 4;
    if (strcmp(list[0]->d_name, ".") || strcmp(list[2]->d_name, "a.txt") || strcmp(list[3]->d_name, "b.txt")) return 5;
    for (int i = 0; i < count; ++i) free(list[i]);
    free(list);
    // macOS opens the path straight away, so a null one fails with a bad address.
    if (opendir(0) != 0 || *__error() != 14) return 6;
    if (scandir(0, &list, 0, by_name) != -1 || *__error() != 14) return 7;
    return 0;
}

int probe_poll(void) {
    int fds[2];
    if (pipe(fds) != 0) return 1;
    struct pollfd p[2] = {{fds[0], POLLIN, 0}, {fds[1], POLLOUT, 0}};
    if (poll(p, 2, 0) != 1 || p[0].revents != 0 || p[1].revents != POLLOUT) return 2;
    write(fds[1], "x", 1);
    if (poll(p, 1, 1000) != 1 || p[0].revents != POLLIN) return 3;
    if (poll_wide(p, 0xdead00000001ul, 0) != 1 || p[0].revents != POLLIN) return 4;
    close(fds[0]);
    close(fds[1]);
    return 0;
}

// libmimalloc maps with fd = VM_MAKE_TAG(100), and expects MADV_DONTNEED to
// keep the data.
int probe_mmap(void) {
    unsigned char* p = mmap(0, 1 << 16, 3, MAP_PRIVATE | MAP_ANON, 100 << 24, 0);
    if (p == (void*)-1) return 1;
    p[0] = 0x5a;
    p[4096] = 0xa5;
    if (madvise(p, 1 << 16, MADV_DONTNEED) != 0) return 2;
    if (p[0] != 0x5a || p[4096] != 0xa5) return 3;
    if (madvise(p, 1 << 16, 7) != 0) return 5;
    if (p[0] != 0 || p[4096] != 0) return 6;
    if (madvise(p, 1 << 16, 8) != 0) return 7;
    munmap(p, 1 << 16);
    // macOS takes MAP_ANON alone as a private mapping.
    p = mmap(0, 4096, 3, MAP_ANON, -1, 0);
    if (p == (void*)-1) return 4;
    p[0] = 1;
    munmap(p, 4096);
    return 0;
}

// Returns -1 when the file system has no user attributes.
int probe_xattr(const char* dir) {
    char path[1024];
    join(path, dir, "xattr.txt");
    if (create(path, "") != 0) return 5;
    if (setxattr(path, "com.nightcap.test", "v1", 2, 0, 0) != 0) return *__error() == 45 ? -1 : 1;
    char value[8] = {0};
    if (getxattr(path, "com.nightcap.test", value, sizeof value, 0, 0) != 2 || strcmp(value, "v1")) return 2;
    if (getxattr(path, "com.nightcap.none", value, sizeof value, 0, 0) != -1 || *__error() != 93) return 3;
    if (setxattr(path, "com.nightcap.test", "v2", 2, 0, 2) != -1 || *__error() != 17) return 4;
    // A null name is a bad address, as the macOS kernel reports it.
    if (getxattr(path, 0, value, sizeof value, 0, 0) != -1 || *__error() != 14) return 6;
    // getxattr looks the path up first.
    if (getxattr("/nonexistent/nightcap", 0, value, sizeof value, 0, 0) != -1 || *__error() != 2) return 9;
    if (setxattr(path, 0, "v", 1, 0, 0) != -1 || *__error() != 14) return 7;
    if (removexattr(path, 0, 0) != -1 || *__error() != 14) return 8;
    return 0;
}

int ioctl(int, unsigned long, ...);

// libuv sets close-on-exec this way.
int probe_fioclex(void) {
    int fds[2];
    if (pipe(fds) != 0) return 1;
    if (fcntl(fds[0], F_GETFD) != 0) return 2;
    if (ioctl(fds[0], 0x20006601) != 0) return 3;
    if (fcntl(fds[0], F_GETFD) != 1) return 4;
    if (ioctl(fds[0], 0x20006602) != 0) return 5;
    if (fcntl(fds[0], F_GETFD) != 0) return 6;
    return 0;
}

int main(void) { return 0; }
