// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Darwin FILE objects wrapping glibc streams. A Darwin FILE is 152 bytes and
// client code reads some of its fields inline, so it can't be a glibc FILE.
// Each one holds its glibc stream in _cookie and leaves the buffering to it:
// _r and _w stay 0, so Darwin's inline getc/putc fall through to __srget and
// __swbuf on every character. printf and puts are forwarded straight to glibc;
// the standard streams wrap glibc's own so the two share one buffer.

#include <sys/random.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <cwchar>

#include "errno.h"
#include "file_overlay.h"
#include "generated/abi.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using DarwinFile = abi::file;

static_assert(abi::DARWIN__IOFBF == _IOFBF && abi::DARWIN__IOLBF == _IOLBF && abi::DARWIN__IONBF == _IONBF);
static_assert(abi::DARWIN_EOF == EOF);

DarwinFile standard[3];
DarwinFile* stdinp = &standard[0];
DarwinFile* stdoutp = &standard[1];
DarwinFile* stderrp = &standard[2];

FILE* host(DarwinFile* file) { return static_cast<FILE*>(file->_cookie); }

void wrap(DarwinFile* file, FILE* stream) {
    *file = {};
    file->_cookie = stream;
    file->_file = static_cast<short>(::fileno(stream));
}

// Darwin's feof_unlocked and ferror_unlocked macros read _flags inline.
void sync_flags(DarwinFile* file) {
    file->_flags = static_cast<short>(file->_flags & ~(abi::DARWIN___SEOF | abi::DARWIN___SERR));
    if (::feof(host(file))) file->_flags = static_cast<short>(file->_flags | abi::DARWIN___SEOF);
    if (::ferror(host(file))) file->_flags = static_cast<short>(file->_flags | abi::DARWIN___SERR);
}

DarwinFile* adopt(FILE* stream) {
    if (stream == nullptr) return nullptr;
    auto* file = new DarwinFile;
    wrap(file, stream);
    return file;
}

DarwinFile* darwin_fopen(const char* path, const char* mode) {
    std::string overlay;
    if (mode != nullptr && mode[0] == 'r' && std::strchr(mode, '+') == nullptr) path = overlay_read_path(path, overlay);
    return adopt(host_call([&] { return ::fopen(path, mode); }));
}

DarwinFile* darwin_fdopen(int fd, const char* mode) {
    return adopt(host_call([&] { return ::fdopen(fd, mode); }));
}

int darwin_fclose(DarwinFile* file) {
    const int result = host_call([&] { return ::fclose(host(file)); });
    if (file < standard || file >= standard + 3) delete file;
    return result;
}

int darwin_fflush(DarwinFile* file) {
    if (file == nullptr) return host_call([] { return ::fflush(nullptr); });
    const int result = host_call([&] { return ::fflush(host(file)); });
    sync_flags(file);
    return result;
}

std::size_t darwin_fread(void* buffer, std::size_t size, std::size_t count, DarwinFile* file) {
    const std::size_t result = host_call([&] { return ::fread(buffer, size, count, host(file)); },
                                         [&](std::size_t done) { return done < count && ::ferror(host(file)); });
    sync_flags(file);
    return result;
}

// Darwin's stdio answers a zero size before it touches the stream.
std::size_t darwin_fwrite(const void* buffer, std::size_t size, std::size_t count, DarwinFile* file) {
    if (size == 0 || count == 0) return 0;
    const std::size_t result = host_call([&] { return ::fwrite(buffer, size, count, host(file)); },
                                         [&](std::size_t done) { return done < count && ::ferror(host(file)); });
    sync_flags(file);
    return result;
}

char* darwin_fgets(char* buffer, int size, DarwinFile* file) {
    if (size <= 0) return nullptr;
    char* result = host_call([&] { return ::fgets(buffer, size, host(file)); });
    sync_flags(file);
    return result;
}

int darwin_fputs(const char* text, DarwinFile* file) {
    const int result = host_call([&] { return ::fputs(text, host(file)); });
    sync_flags(file);
    return result;
}

int darwin_fputc(int c, DarwinFile* file) {
    const int result = host_call([&] { return ::fputc(c, host(file)); });
    sync_flags(file);
    return result;
}

int darwin_getc(DarwinFile* file) {
    const int result = host_call([&] { return ::getc(host(file)); });
    sync_flags(file);
    return result;
}

int darwin_fgetc(DarwinFile* file) {
    const int result = host_call([&] { return ::fgetc(host(file)); });
    sync_flags(file);
    return result;
}

int darwin_getchar() { return darwin_fgetc(stdinp); }

void darwin_flockfile(DarwinFile* file) { ::flockfile(host(file)); }
void darwin_funlockfile(DarwinFile* file) { ::funlockfile(host(file)); }

int darwin_ungetc(int c, DarwinFile* file) {
    const int result = host_call([&] { return ::ungetc(c, host(file)); });
    sync_flags(file);
    return result;
}

// Wide calls fail with WEOF, which is unsigned here.
constexpr auto weof = [](wint_t result) { return result == WEOF; };

wint_t darwin_getwc(DarwinFile* file) {
    const wint_t result = host_call([&] { return ::getwc(host(file)); }, weof);
    sync_flags(file);
    return result;
}

wint_t darwin_ungetwc(wint_t c, DarwinFile* file) {
    const wint_t result = host_call([&] { return ::ungetwc(c, host(file)); }, weof);
    sync_flags(file);
    return result;
}

wint_t darwin_fputwc(wchar_t c, DarwinFile* file) {
    const wint_t result = host_call([&] { return ::fputwc(c, host(file)); }, weof);
    sync_flags(file);
    return result;
}

int darwin_vfprintf(DarwinFile* file, const char* format, va_list args) {
    const int result = host_call([&] { return ::vfprintf(host(file), format, args); });
    sync_flags(file);
    return result;
}

// Fortified sprintf: a result that would pass the destination's size aborts,
// as Darwin's __chk_fail does. A size of ~0 means the compiler didn't know it.
int darwin_sprintf_chk(char* dest, int, std::size_t size, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int result = size == static_cast<std::size_t>(-1) ? std::vsprintf(dest, format, args)
                                                            : std::vsnprintf(dest, size, format, args);
    va_end(args);
    if (result >= 0 && size != static_cast<std::size_t>(-1) && static_cast<std::size_t>(result) >= size) {
        std::fputs("nightcap: __sprintf_chk: buffer overflow detected\n", stderr);
        std::abort();
    }
    return result;
}

int darwin_fprintf(DarwinFile* file, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int result = darwin_vfprintf(file, format, args);
    va_end(args);
    return result;
}

// The slow paths of Darwin's inline getc and putc. Resetting _r and _w keeps
// every later character coming here.
int darwin_srget(DarwinFile* file) {
    file->_r = 0;
    const int result = host_call([&] { return ::fgetc(host(file)); });
    sync_flags(file);
    return result;
}

int darwin_swbuf(int c, DarwinFile* file) {
    file->_w = 0;
    return darwin_fputc(c, file);
}

int darwin_fseeko(DarwinFile* file, off_t offset, int whence) {
    const int result = host_call([&] { return ::fseeko(host(file), offset, whence); });
    sync_flags(file);
    return result;
}

int darwin_fseek(DarwinFile* file, long offset, int whence) { return darwin_fseeko(file, offset, whence); }

off_t darwin_ftello(DarwinFile* file) {
    return host_call([&] { return ::ftello(host(file)); });
}

long darwin_ftell(DarwinFile* file) {
    return host_call([&] { return ::ftell(host(file)); });
}

void darwin_rewind(DarwinFile* file) {
    ::rewind(host(file));
    sync_flags(file);
}

void darwin_clearerr(DarwinFile* file) {
    ::clearerr(host(file));
    sync_flags(file);
}

int darwin_feof(DarwinFile* file) { return ::feof(host(file)); }
int darwin_ferror(DarwinFile* file) { return ::ferror(host(file)); }
int darwin_fileno(DarwinFile* file) { return ::fileno(host(file)); }

int darwin_setvbuf(DarwinFile* file, char* buffer, int mode, std::size_t size) {
    return host_call([&] { return ::setvbuf(host(file), buffer, mode, size); });
}

void darwin_setbuf(DarwinFile* file, char* buffer) { ::setbuf(host(file), buffer); }

// A free name in dir, as Darwin's mktemp makes one: prefix plus six random
// characters. Null when dir is not a directory.
char* temp_name_in(const char* dir, const char* prefix) {
    struct stat info{};
    if (dir == nullptr || dir[0] == '\0' || ::stat(dir, &info) != 0 || !S_ISDIR(info.st_mode)) return nullptr;
    std::string base = dir;
    if (base.back() != '/') base += '/';
    base += prefix;
    constexpr std::size_t kMaxPath = 1024;
    if (base.size() + 6 >= kMaxPath) return nullptr;
    static constexpr char kChars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    for (int attempt = 0; attempt < 100; ++attempt) {
        unsigned char random[6];
        if (::getrandom(random, sizeof random, 0) != static_cast<ssize_t>(sizeof random)) return nullptr;
        std::string name = base;
        for (unsigned char r : random) name += kChars[r % (sizeof kChars - 1)];
        if (::lstat(name.c_str(), &info) != 0 && errno == ENOENT) return strdup(name.c_str());
    }
    return nullptr;
}

// Darwin tries $TMPDIR, then dir, then P_tmpdir, then /tmp.
char* darwin_tempnam(const char* dir, const char* prefix) {
    if (prefix == nullptr) prefix = "tmp.";
    const char* const candidates[] = {std::getenv("TMPDIR"), dir, "/var/tmp/", "/tmp/"};
    for (const char* candidate : candidates) {
        if (char* name = temp_name_in(candidate, prefix)) return name;
    }
    store_host_errno();
    return nullptr;
}

}  // namespace

void register_stdio(loader::HostLibrary& library) {
    wrap(stdinp, stdin);
    wrap(stdoutp, stdout);
    wrap(stderrp, stderr);
    define(library, "___stdinp", &stdinp);
    define(library, "___stdoutp", &stdoutp);
    define(library, "___stderrp", &stderrp);
    define(library, "_fopen", &darwin_fopen);
    define(library, "_fopen$DARWIN_EXTSN", &darwin_fopen);
    define(library, "_fdopen", &darwin_fdopen);
    define(library, "_fclose", &darwin_fclose);
    define(library, "_fflush", &darwin_fflush);
    define(library, "_fread", &darwin_fread);
    define(library, "_fwrite", &darwin_fwrite);
    define(library, "_fgets", &darwin_fgets);
    define(library, "_fputs", &darwin_fputs);
    define(library, "_fputc", &darwin_fputc);
    define(library, "_getc", &darwin_getc);
    define(library, "_fgetc", &darwin_fgetc);
    define(library, "_ungetc", &darwin_ungetc);
    define(library, "_getchar", &darwin_getchar);
    define(library, "_flockfile", &darwin_flockfile);
    define(library, "_funlockfile", &darwin_funlockfile);
    define(library, "_getwc", &darwin_getwc);
    define(library, "_ungetwc", &darwin_ungetwc);
    define(library, "_fputwc", &darwin_fputwc);
    define(library, "_fprintf", &darwin_fprintf);
    define(library, "_vfprintf", &darwin_vfprintf);
    define(library, "___sprintf_chk", &darwin_sprintf_chk);
    define(library, "___srget", &darwin_srget);
    define(library, "___swbuf", &darwin_swbuf);
    define(library, "_fseek", &darwin_fseek);
    define(library, "_fseeko", &darwin_fseeko);
    define(library, "_ftell", &darwin_ftell);
    define(library, "_ftello", &darwin_ftello);
    define(library, "_rewind", &darwin_rewind);
    define(library, "_clearerr", &darwin_clearerr);
    define(library, "_feof", &darwin_feof);
    define(library, "_ferror", &darwin_ferror);
    define(library, "_fileno", &darwin_fileno);
    define(library, "_setvbuf", &darwin_setvbuf);
    define(library, "_setbuf", &darwin_setbuf);
    define(library, "_tempnam", &darwin_tempnam);
}

}  // namespace nightcap::darwin
