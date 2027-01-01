/*
 * Copyright (c) 2015-2019 Contributors as noted in the AUTHORS file
 *
 * This file is part of Solo5, a sandboxed execution environment.
 *
 * Permission to use, copy, modify, and/or distribute this software
 * for any purpose with or without fee is hereby granted, provided
 * that the above copyright notice and this permission notice appear
 * in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL
 * WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE
 * AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR
 * CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS
 * OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT,
 * NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
 * CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

#include "bindings.h"

/*
 * System calls on AIX. The numbers are assigned by the running kernel, so
 * unlike on Linux they cannot be compiled in: the tender passes a descriptor
 * for each of them in struct spt_boot_info.
 */
static const struct spt_aix_syscall *sys;
static const int *sys_errno;

/* Defined in sys_aix_call_ppc64.S. */
long sys_aix_call(long a, long b, long c, long d,
                  const struct spt_aix_syscall *sc);

void sys_aix_init(const struct spt_boot_info *bi)
{
    sys = bi->sys;
    sys_errno = bi->sys_errno;
}

/*
 * AIX system calls return -1 and set errno. Return -errno instead, as the
 * bindings expect.
 */
static long call(enum spt_aix_sys nr, long a, long b, long c, long d)
{
    long rc = sys_aix_call(a, b, c, d, &sys[nr]);
    if (rc == -1)
        return -(long)*(const volatile int *)sys_errno;
    return rc;
}

long sys_read(long fd, void *buf, long size)
{
    return call(SPT_AIX_SYS_READ, fd, (long)buf, size, 0);
}

long sys_write(long fd, const void *buf, long size)
{
    return call(SPT_AIX_SYS_WRITE, fd, (long)buf, size, 0);
}

long sys_pread64(long fd, void *buf, long size, long pos)
{
    return call(SPT_AIX_SYS_PREAD, fd, (long)buf, size, pos);
}

long sys_pwrite64(long fd, const void *buf, long size, long pos)
{
    return call(SPT_AIX_SYS_PWRITE, fd, (long)buf, size, pos);
}

void sys_exit_group(long status)
{
    call(SPT_AIX_SYS_EXIT, status, 0, 0, 0);

    for (;;)
        ;
}

long sys_clock_gettime(const long which, void *ts)
{
    /*
     * The kernel has a 32-bit tv_nsec and leaves the padding after it alone,
     * unlike struct timespec in the AIX headers.
     */
    struct {
        int64_t tv_sec;
        int32_t tv_nsec;
    } kts;
    struct sys_timespec *out = ts;

    long rc = call(SPT_AIX_SYS_CLOCK_GETTIME, which, (long)&kts, 0, 0);
    if (rc == 0) {
        out->tv_sec = kts.tv_sec;
        out->tv_nsec = kts.tv_nsec;
    }
    return rc;
}

long sys_poll(struct sys_pollfd *fds, long nfds, long timeout_ms)
{
    return call(SPT_AIX_SYS_POLL, (long)fds, nfds, timeout_ms, 0);
}
