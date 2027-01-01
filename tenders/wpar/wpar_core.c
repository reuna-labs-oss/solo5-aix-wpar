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
 * wpar_core.c: Core functionality for the AIX WPAR tender.
 *
 * Compared to spt_core.c:
 *
 * - There is no seccomp filter; see WPAR.md, "Confinement".
 * - There is no epoll or timerfd set up here: the guest calls poll() itself.
 * - The guest gets the system calls it needs from us, see spt_abi.h.
 */

#include <assert.h>
#include <err.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/cache.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>

#include "wpar.h"

static bool use_exec_heap = false;

struct wpar *wpar_init(size_t mem_size)
{
    struct wpar *w = malloc(sizeof(struct wpar));
    if (w == NULL)
        err(1, "malloc");
    memset(w, 0, sizeof(struct wpar));

    assert(mem_size > SPT_HOST_MEM_BASE);
    if (mem_size > WPAR_GUEST_MEM_LIMIT)
        errx(1, "Maximum guest memory size (%llu MB) exceeded.",
             (WPAR_GUEST_MEM_LIMIT - SPT_HOST_MEM_BASE) >> 20);

    int prot = PROT_READ | PROT_WRITE | (use_exec_heap ? PROT_EXEC : 0);
    w->mem =
        mmap((void *)(uintptr_t)SPT_HOST_MEM_BASE, mem_size - SPT_HOST_MEM_BASE,
             prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (w->mem == MAP_FAILED)
        err(1, "Error allocating guest memory");
    assert(w->mem == (void *)(uintptr_t)SPT_HOST_MEM_BASE);
    w->mem -= SPT_HOST_MEM_BASE;
    w->mem_size = mem_size;

    return w;
}

int wpar_guest_mprotect(void *t_arg, uint64_t addr_start, uint64_t addr_end,
                        int prot)
{
    struct wpar *w = t_arg;

    assert(addr_start <= w->mem_size);
    assert(addr_end <= w->mem_size);
    assert(addr_start < addr_end);

    uint8_t *vaddr_start = w->mem + addr_start;
    assert(vaddr_start >= w->mem);
    size_t size = addr_end - addr_start;
    assert(size > 0 && size <= w->mem_size);

    /*
     * POWER does not keep the instruction cache coherent with stores, and the
     * code was just copied here.
     */
    if (prot & PROT_EXEC)
        _sync_cache_range((caddr_t)vaddr_start, size);

    return mprotect(vaddr_start, size, prot);
}

/*
 * The system calls in the order of enum spt_aix_sys. These names are the
 * kernel's own, imported from /unix by libc and by wpar.imp, and "calling" one
 * goes straight to the kernel. Their addresses are those of descriptors which
 * hold what the guest needs.
 */
extern int kread(), kwrite(), kpread(), kpwrite(), _clock_gettime(), _poll();

static void setup_syscalls(struct spt_boot_info *bi)
{
    const void *const descs[SPT_AIX_SYS_MAX] = {
        [SPT_AIX_SYS_READ] = (const void *)kread,
        [SPT_AIX_SYS_WRITE] = (const void *)kwrite,
        [SPT_AIX_SYS_PREAD] = (const void *)kpread,
        [SPT_AIX_SYS_PWRITE] = (const void *)kpwrite,
        [SPT_AIX_SYS_EXIT] = (const void *)_exit,
        [SPT_AIX_SYS_CLOCK_GETTIME] = (const void *)_clock_gettime,
        [SPT_AIX_SYS_POLL] = (const void *)_poll,
    };

    for (int i = 0; i < SPT_AIX_SYS_MAX; i++)
        memcpy(&bi->sys[i], descs[i], sizeof bi->sys[i]);

    /* The address of errno is the same for the life of the process. */
    bi->sys_errno = &errno;
}

static void setup_cmdline(uint8_t *cmdline, int argc, char **argv)
{
    size_t cmdline_free = SPT_CMDLINE_SIZE;

    cmdline[0] = 0;

    for (; *argv; argc--, argv++) {
        size_t alen = snprintf((char *)cmdline, cmdline_free, "%s%s", *argv,
                               (argc > 1) ? " " : "");
        if (alen >= cmdline_free) {
            errx(1, "Guest command line too long (max=%d characters)",
                 SPT_CMDLINE_SIZE - 1);
            break;
        }
        cmdline_free -= alen;
        cmdline += alen;
    }
}

void wpar_boot_info_init(struct wpar *w, uint64_t p_end, int cmdline_argc,
                         char **cmdline_argv, struct mft *mft, size_t mft_size)
{
    uint64_t lowmem_pos = SPT_BOOT_INFO_BASE;

    struct spt_boot_info *bi = (struct spt_boot_info *)(w->mem + lowmem_pos);
    lowmem_pos += sizeof(struct spt_boot_info);

    bi->mem_size = w->mem_size;
    bi->kernel_end = p_end;

    bi->epollfd = -1;
    bi->timerfd = -1;
    setup_syscalls(bi);

    bi->mft = (void *)lowmem_pos;
    memcpy(w->mem + lowmem_pos, mft, mft_size);
    lowmem_pos += mft_size;

    bi->cmdline = (void *)lowmem_pos;
    setup_cmdline(w->mem + lowmem_pos, cmdline_argc, cmdline_argv);
    lowmem_pos += SPT_CMDLINE_SIZE;

    w->bi = bi;
}

void wpar_run(struct wpar *w, uint64_t p_entry)
{
    /*
     * The guest is an ELFv2 executable: its entry point is a plain address, not
     * a function descriptor as in AIX code, and must be in r12. Leave a stack
     * frame for it to save its registers in; the back chain in there is already
     * zero.
     */
    register uint64_t sp __asm__("r4") = w->mem_size - 112;
    register uint64_t arg __asm__("r3") =
        (uint64_t)(w->mem + SPT_BOOT_INFO_BASE);
    register uint64_t entry __asm__("r12") = (uint64_t)(w->mem + p_entry);

    __asm__ __volatile__("mtctr 12\n\t"
                         "mr 1, 4\n\t"
                         "bctr"
                         :
                         : "r"(sp), "r"(arg), "r"(entry)
                         : "memory");
    __builtin_unreachable();
}

static int handle_cmdarg(char *cmdarg, struct mft *mft __attribute__((unused)))
{
    if (!strncmp("--x-exec-heap", cmdarg, 13)) {
        warnx("WARNING: The use of --x-exec-heap is dangerous and not"
              " recommended as it makes the heap and stack executable.");
        use_exec_heap = true;
        return 0;
    }
    return -1;
}

static int setup(struct wpar *w __attribute__((unused)),
                 struct mft *mft __attribute__((unused)))
{
    return 0;
}

static const char *usage(void)
{
    return "--x-exec-heap (make the heap executable)."
           " WARNING: This option is dangerous and not recommended as it"
           " makes the heap and stack executable.";
}

DECLARE_MODULE(core, .setup = setup, .handle_cmdarg = handle_cmdarg,
               .usage = usage)
