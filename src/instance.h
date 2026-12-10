/* instance.h - one NSO at a time. The first NSO takes an exclusive lock (flock, LOCK_EX | LOCK_NB) on
 * <runtime dir>/nso-<uid>.lock and writes its PID into it; a second NSO finds the lock held, says so and
 * exits. The runtime dir is $XDG_RUNTIME_DIR, else /tmp. The kernel drops the lock when the process ends,
 * also on a crash, so a stale file never blocks. nobuild uses the same file to close a running NSO before
 * it launches one (nobuild.c). Linux only. */
#ifndef NSO_INSTANCE_H
#define NSO_INSTANCE_H
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static inline void NsoInstance_LockPath(char *out, size_t n)
{
    const char *dir = getenv("XDG_RUNTIME_DIR");
    if (!dir || dir[0] != '/') dir = "/tmp";
    snprintf(out, n, "%s/nso-%lu.lock", dir, (unsigned long)getuid());
}

/* Takes the lock and writes the PID. Returns the fd (kept open while NSO runs), -1 when another NSO holds
 * it (*otherPid = its PID when the file has one), -2 when the file cannot be opened (NSO runs anyway). */
static inline int NsoInstance_Lock(const char *path, long *otherPid)
{
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (otherPid) *otherPid = 0;
    if (fd < 0) return -2;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        char buf[32] = "";
        ssize_t r = pread(fd, buf, sizeof(buf) - 1, 0);
        if (r > 0 && otherPid) *otherPid = strtol(buf, NULL, 10);
        close(fd);
        return -1;
    }
    if (ftruncate(fd, 0) == 0) dprintf(fd, "%ld\n", (long)getpid());
    return fd;
}

#endif
