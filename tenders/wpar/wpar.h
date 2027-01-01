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
 * wpar.h: wpar tender internal API definitions.
 *
 * The wpar tender is the AIX WPAR port of Solo5's spt (Secure Process Tender).
 * It runs the unikernel as a plain AIX process, normally inside a WPAR.
 *
 * It confines the guest with /proc: see WPAR.md, "Confinement".
 */

#ifndef WPAR_H
#define WPAR_H

#include <inttypes.h>
#include <err.h>
#include <stdbool.h>

#include "../common/cc.h"
#include "../common/elf.h"
#include "../common/mft.h"
#include "spt_abi.h"

/*
 * The guest is a solo5-spt unikernel built for big-endian ppc64. See
 * SPT_ABI_AIX in spt_abi.h for the differences from spt on Linux.
 */

/*
 * The guest shares the address space of the tender, whose text starts at 4 GB.
 */
#define WPAR_GUEST_MEM_LIMIT 0x100000000ULL

/*
 * As on spt, guest and host addresses are identical: (mem) is address 0 and
 * (mem_size) is the end of guest memory. Only addresses from SPT_HOST_MEM_BASE
 * up are mapped.
 */
struct wpar {
    uint8_t *mem;
    size_t mem_size;
    struct spt_boot_info *bi;
};

struct wpar *wpar_init(size_t mem_size);

int wpar_guest_mprotect(void *t_arg, uint64_t addr_start, uint64_t addr_end,
                        int prot);

void wpar_boot_info_init(struct wpar *w, uint64_t p_end, int cmdline_argc,
                         char **cmdline_argv, struct mft *mft, size_t mft_size);

void wpar_confine(const struct wpar *w, const struct mft *mft);

void wpar_run(struct wpar *w, uint64_t p_entry);

/*
 * Operations provided by a module. (setup) is required; others are optional.
 */
struct wpar_module_ops {
    int (*setup)(struct wpar *w, struct mft *mft);
    int (*handle_cmdarg)(char *cmdarg, struct mft *mft);
    const char *(*usage)(void);
};

struct wpar_module {
    const char name[32];
    struct wpar_module_ops ops;
};

/*
 * The spt tender collects its modules in an ELF section. XCOFF has no such
 * sections, so list them here and in wpar_modules[].
 */
extern const struct wpar_module wpar_module_core;
extern const struct wpar_module wpar_module_net;
extern const struct wpar_module wpar_module_block;

#define DECLARE_MODULE(module_name, ...)                                       \
    const struct wpar_module wpar_module_##module_name = {                     \
        .name = #module_name,                                                  \
        .ops = {__VA_ARGS__}};

#endif /* WPAR_H */
