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
 * long sys_aix_call(long a, long b, long c, long d,
 *                   const struct spt_aix_syscall *sc);
 *
 * Make an AIX system call: branch to the kernel's entry point with the system
 * call number in r2 and the arguments in r3 onwards. r2 is the TOC pointer for
 * the rest of the guest, so preserve it. The frame has the layout the AIX ABI
 * requires: a 48-byte linkage area and 64 bytes for parameters.
 */
#define ENTRY(x) .text; .globl x; .type x,@function; x:
#define END(x)   .size x, . - x

ENTRY(sys_aix_call)
	mflr 0
	std 0, 16(1)
	stdu 1, -128(1)
	std 2, 112(1)
	ld 0, 0(7)
	ld 2, 8(7)
	mtctr 0
	bctrl
	ld 2, 112(1)
	addi 1, 1, 128
	ld 0, 16(1)
	mtlr 0
	blr
END(sys_aix_call)

#include "../noexecstack.h"
