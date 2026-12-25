#ifndef BLINK_RUNTIME_ERRNO_H
#define BLINK_RUNTIME_ERRNO_H

// Vendored shim for strerror(3). The C prototype returns `char*`, which is a
// third type distinct from both `int8_t*` and `uint8_t*` under gcc — so no @ffi
// binding of the raw `strerror` symbol can avoid a conflicting-types error once
// <string.h> is in scope. Wrapping it here keeps the char* entirely on the C
// side and hands Blink a `const char*` (an owned GC copy). std.fs binds this
// symbol via @ffi to render FsError's Display message.
//
// strerror_r (not strerror) because the runtime ships threads: strerror shares
// one process-wide buffer, so a concurrent call could overwrite it mid-copy.
// glibc, where runtime_core.h sets _GNU_SOURCE, selects the GNU variant (returns
// a pointer that may or may not be the buffer); _POSIX_C_SOURCE alone, macOS, and
// musl even past _GNU_SOURCE select the XSI variant (int return, always fills the
// buffer) — both are handled.
//
// Declaration is unconditional; the body is guarded by BLINK_RUNTIME_DECLS_ONLY
// so the archive monolith holds the one definition and every other TU sees only
// the declaration (the same split runtime_core.h uses for blink_strdup).
#include <string.h>

BLINK_RT_FN const char* blink_strerror(int64_t code);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_strerror(int64_t code) {
    char buf[256];
    buf[0] = '\0';
#if defined(__GLIBC__) && defined(_GNU_SOURCE)
    const char* msg = strerror_r((int)code, buf, sizeof(buf));
    return blink_str_from_cstr_gc(msg ? msg : "unknown error");
#else
    if (strerror_r((int)code, buf, sizeof(buf)) != 0) {
        return blink_str_from_cstr_gc("unknown error");
    }
    return blink_str_from_cstr_gc(buf);
#endif
}
#endif

#include <errno.h>

// The fd and entropy calls std.libc binds. Each returns its count (0 for getentropy) or
// -errno, so the code comes back in the call's own result and no later read of errno, a
// value that any libc call in between may change, is needed.
#include <unistd.h>
#include <sys/socket.h>
#if defined(__APPLE__)
#include <sys/random.h>
#endif

BLINK_RT_FN int64_t blink_read(int32_t fd, void* buf, uint64_t count);
BLINK_RT_FN int64_t blink_write(int32_t fd, const void* buf, uint64_t count);
BLINK_RT_FN int64_t blink_recv(int32_t fd, void* buf, uint64_t len, int32_t flags);
BLINK_RT_FN int64_t blink_send(int32_t fd, const void* buf, uint64_t len, int32_t flags);
BLINK_RT_FN int32_t blink_getentropy(void* buf, uint64_t buflen);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static int64_t blink_read_blocking(int32_t fd, void* buf, uint64_t count) {
    ssize_t n = read(fd, buf, (size_t)count);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}

BLINK_RT_FN int64_t blink_read(int32_t fd, void* buf, uint64_t count) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_read_blocking(fd, buf, count);
    blink_foreign_wait_exit(w);
    return r;
}
BLINK_UNUSED static int64_t blink_write_blocking(int32_t fd, const void* buf, uint64_t count) {
    ssize_t n = write(fd, buf, (size_t)count);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}

BLINK_RT_FN int64_t blink_write(int32_t fd, const void* buf, uint64_t count) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_write_blocking(fd, buf, count);
    blink_foreign_wait_exit(w);
    return r;
}
BLINK_UNUSED static int64_t blink_recv_blocking(int32_t fd, void* buf, uint64_t len, int32_t flags) {
    ssize_t n = recv(fd, buf, (size_t)len, flags);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}

BLINK_RT_FN int64_t blink_recv(int32_t fd, void* buf, uint64_t len, int32_t flags) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_recv_blocking(fd, buf, len, flags);
    blink_foreign_wait_exit(w);
    return r;
}
BLINK_UNUSED static int64_t blink_send_blocking(int32_t fd, const void* buf, uint64_t len, int32_t flags) {
    ssize_t n = send(fd, buf, (size_t)len, flags);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}

BLINK_RT_FN int64_t blink_send(int32_t fd, const void* buf, uint64_t len, int32_t flags) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_send_blocking(fd, buf, len, flags);
    blink_foreign_wait_exit(w);
    return r;
}
BLINK_RT_FN int32_t blink_getentropy(void* buf, uint64_t buflen) {
    int w = blink_foreign_wait_enter();
    int32_t r = getentropy(buf, (size_t)buflen) == 0 ? 0 : -(int32_t)errno;
    blink_foreign_wait_exit(w);
    return r;
}
#endif

// The path and process calls the compiler's own fd and file code makes. Each returns its
// result (0, an fd, a pid or a length, never negative on success) or -errno, so a caller tests
// `< 0` and reads the code from the result, with no later read of errno.
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>

BLINK_RT_FN int64_t blink_rmdir(const void* path);
BLINK_RT_FN int64_t blink_mkdir(const void* path, uint32_t mode);
BLINK_RT_FN int64_t blink_open(const void* path, int32_t flags);
BLINK_RT_FN int64_t blink_access(const void* path, int32_t mode);
BLINK_RT_FN int64_t blink_waitpid(int32_t pid, int32_t* status, int32_t options);
BLINK_RT_FN int64_t blink_readlink(const void* path, void* buf, uint64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_rmdir(const void* path) {
    return rmdir((const char*)path) == 0 ? 0 : -(int64_t)errno;
}
BLINK_RT_FN int64_t blink_mkdir(const void* path, uint32_t mode) {
    return mkdir((const char*)path, (mode_t)mode) == 0 ? 0 : -(int64_t)errno;
}
BLINK_UNUSED static int64_t blink_open_blocking(const void* path, int32_t flags) {
    int fd = open((const char*)path, flags);
    return fd < 0 ? -(int64_t)errno : (int64_t)fd;
}

BLINK_RT_FN int64_t blink_open(const void* path, int32_t flags) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_open_blocking(path, flags);
    blink_foreign_wait_exit(w);
    return r;
}
BLINK_RT_FN int64_t blink_access(const void* path, int32_t mode) {
    return access((const char*)path, mode) == 0 ? 0 : -(int64_t)errno;
}
BLINK_UNUSED static int64_t blink_waitpid_blocking(int32_t pid, int32_t* status, int32_t options) {
    int st = 0;
    pid_t r = waitpid((pid_t)pid, &st, options);
    if (r < 0) return -(int64_t)errno;
    if (status) *status = (int32_t)st;
    return (int64_t)r;
}

BLINK_RT_FN int64_t blink_waitpid(int32_t pid, int32_t* status, int32_t options) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_waitpid_blocking(pid, status, options);
    blink_foreign_wait_exit(w);
    return r;
}
BLINK_RT_FN int64_t blink_readlink(const void* path, void* buf, uint64_t size) {
    ssize_t n = readlink((const char*)path, (char*)buf, (size_t)size);
    return n < 0 ? -(int64_t)errno : (int64_t)n;
}
#endif

#endif
