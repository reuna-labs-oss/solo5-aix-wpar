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
 * wpar_module_block.c: Block device module for the AIX WPAR tender.
 *
 * This module is a straightforward port of spt_module_block.c, without the
 * seccomp rules. Writes beyond the capacity are refused by a limit on the file
 * size that wpar_confine.c sets, if it can; see WPAR.md, "Confinement".
 */

#define _FILE_OFFSET_BITS 64
#include <assert.h>
#include <err.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#include "../common/block_attach.h"
#include "wpar.h"

static bool module_in_use;

#define BLOCK_PREFIX             "--block:"
#define BLOCK_SECTOR_SIZE_PREFIX "--block-sector-size:"

static int handle_cmdarg(char *cmdarg, struct mft *mft)
{
    enum {
        opt_block,
        opt_block_size,
    } which;

    if (strncmp(BLOCK_PREFIX, cmdarg, sizeof(BLOCK_PREFIX) - 1) == 0)
        which = opt_block;
    else if (strncmp(BLOCK_SECTOR_SIZE_PREFIX, cmdarg,
                     sizeof(BLOCK_SECTOR_SIZE_PREFIX) - 1) == 0)
        which = opt_block_size;
    else
        return -1;

    char name[MFT_NAME_SIZE];

    if (which == opt_block) {
        char path[PATH_MAX + 1];
        int rc = sscanf(cmdarg,
                        "--block:%" XSTR(MFT_NAME_MAX) "[A-Za-z0-9]="
                                                       "%" XSTR(PATH_MAX) "s",
                        name, path);
        if (rc != 2)
            return -1;

        struct mft_entry *e =
            mft_get_by_name(mft, name, MFT_DEV_BLOCK_BASIC, NULL);
        if (e == NULL) {
            warnx("Resource not declared in manifest: '%s'", name);
            return -1;
        }
        off_t capacity;
        int fd = block_attach(path, &capacity);
        e->u.block_basic.capacity = capacity;
        e->b.hostfd = fd;
        e->attached = true;
        module_in_use = true;
    } else if (which == opt_block_size) {
        uint16_t block_size;
        int rc =
            sscanf(cmdarg,
                   "--block-sector-size:%" XSTR(MFT_NAME_MAX) "[A-Za-z0-9]="
                                                              "%hu",
                   name, &block_size);
        if (rc != 2)
            return -1;
        if (block_size < 512 || block_size & (block_size - 1)) {
            warnx("Block size must be a power of 2 greater than or equal 512");
            return -1;
        }
        struct mft_entry *e =
            mft_get_by_name(mft, name, MFT_DEV_BLOCK_BASIC, NULL);
        if (e == NULL) {
            warnx("Resource not declared in manifest: '%s'", name);
            return -1;
        }
        e->u.block_basic.block_size = block_size;
    }

    return 0;
}

static int setup(struct wpar *w __attribute__((unused)), struct mft *mft)
{
    if (!module_in_use)
        return 0;

    for (unsigned i = 0; i != mft->entries; i++) {
        if (mft->e[i].type != MFT_DEV_BLOCK_BASIC || !mft->e[i].attached)
            continue;

        if (mft->e[i].u.block_basic.block_size == 0)
            mft->e[i].u.block_basic.block_size = 512;

        const char *name = mft->e[i].name;
        uint16_t block_size = mft->e[i].u.block_basic.block_size;
        off_t capacity = mft->e[i].u.block_basic.capacity;

        assert((block_size & (block_size - 1)) == 0);
        if ((capacity & (block_size - 1)) != 0)
            errx(1,
                 "%." XSTR(MFT_NAME_MAX) "s: Backing storage size must be "
                                         "block aligned (%hu bytes)",
                 name, block_size);
        if (capacity < block_size)
            errx(1,
                 "%." XSTR(MFT_NAME_MAX) "s: Backing storage must be at least "
                                         "1 block (%hu bytes) in size",
                 name, block_size);
    }

    return 0;
}

static const char *usage(void)
{
    return "--block:NAME=PATH (attach block device/file at PATH as block "
           "storage NAME)\n"
           "  [ --block-sector-size:NAME=SECTORSIZE ] (set sector size for "
           "block device NAME; must be a power of two >= 512)";
}

DECLARE_MODULE(block, .setup = setup, .handle_cmdarg = handle_cmdarg,
               .usage = usage)
