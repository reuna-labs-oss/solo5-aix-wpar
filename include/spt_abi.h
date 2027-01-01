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

/*
 * spt_abi.h: spt guest/tender interface definitions.
 *
 * This header file must be kept self-contained with no external dependencies
 * other than C99 headers.
 */

#ifndef SPT_ABI_H
#define SPT_ABI_H

#include <stddef.h>
#include <stdint.h>
#include "elf_abi.h"

/*
 * ABI version. This must be incremented before cutting a release of Solo5 if
 * any material changes are made to the interfaces or data structures defined
 * in this file.
 */

#define SPT_ABI_VERSION 2

/*
 * AIX hosts (the wpar tender) differ from the other spt hosts in two ways:
 *
 * - The first three 256 MB segments of a process belong to the system, so
 *   guest memory starts at 0x30000000 instead of just above address 0.
 * - System call numbers are not fixed. The kernel hands every process a
 *   descriptor (entry point and number) for each system call it imports, so
 *   the tender passes the ones a guest needs in struct spt_boot_info.
 *
 * Guests for AIX are the only big-endian ppc64 ones.
 */
#if defined(_AIX) || (defined(__powerpc64__) && defined(__BIG_ENDIAN__))
#define SPT_ABI_AIX 1
#endif

/*
 * The lowest memory address at which we can mmap() memory on the host. See
 * spt_main.c for an explanation.
 */
#ifdef SPT_ABI_AIX
#define SPT_HOST_MEM_BASE 0x30000000
#else
#define SPT_HOST_MEM_BASE 0x10000
#endif

/*
 * Lowest virtual address at which guests can be loaded. Must match TEXT_START
 * in bindings/solo5.lds.
 */
#ifdef SPT_ABI_AIX
#define SPT_GUEST_MIN_BASE (SPT_HOST_MEM_BASE + 0x100000)
#else
#define SPT_GUEST_MIN_BASE 0x100000
#endif

#ifdef SPT_ABI_AIX
/*
 * The system calls available to a guest on AIX, as indexes into
 * spt_boot_info.sys[].
 */
enum spt_aix_sys {
    SPT_AIX_SYS_READ,
    SPT_AIX_SYS_WRITE,
    SPT_AIX_SYS_PREAD,
    SPT_AIX_SYS_PWRITE,
    SPT_AIX_SYS_EXIT,
    SPT_AIX_SYS_CLOCK_GETTIME,
    SPT_AIX_SYS_POLL,
    SPT_AIX_SYS_MAX
};

struct spt_aix_syscall {
    uint64_t entry; /* Address to branch to */
    uint64_t number; /* System call number, passed in r2 */
};
#endif

/*
 * A pointer to this structure is passed by the tender as the sole argument to
 * the guest entrypoint.
 */
struct spt_boot_info {
    uint64_t mem_size; /* Memory size in bytes */
    uint64_t kernel_end; /* Address of end of kernel */
    const char *cmdline; /* Address of command line (C string) */
    const void *mft; /* Address of application manifest */
    int epollfd; /* epoll() set for yield() */
    int timerfd; /* internal timerfd for yield() */
#ifdef SPT_ABI_AIX
    /* epollfd and timerfd are not used on AIX: yield() uses poll(). */
    struct spt_aix_syscall sys[SPT_AIX_SYS_MAX];
    const int *sys_errno; /* Where the kernel stores errno */
#endif
};

/*
 * Identifier (data.u64) for internal timerfd in epoll() set.
 */
#define SPT_INTERNAL_TIMERFD (~1U)

/*
 * Guest low memory layout.
 */
#define SPT_BOOT_INFO_BASE (SPT_HOST_MEM_BASE + 0x1000)

/*
 * Maximum size of guest command line, including the string terminator.
 */
#define SPT_CMDLINE_SIZE 8192

#endif /* SPT_ABI_H */
