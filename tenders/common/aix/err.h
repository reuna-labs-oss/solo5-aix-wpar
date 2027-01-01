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
 * err.h: The BSD err(3) functions, which AIX does not have.
 */

#ifndef COMMON_AIX_ERR_H
#define COMMON_AIX_ERR_H

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__attribute__((format(printf, 2, 0))) static inline void
aix_vwarn(int errnum, const char *fmt, va_list ap)
{
    fprintf(stderr, "solo5-wpar: ");
    vfprintf(stderr, fmt, ap);
    if (errnum != 0)
        fprintf(stderr, ": %s", strerror(errnum));
    fprintf(stderr, "\n");
}

__attribute__((format(printf, 1, 2))) static inline void warn(const char *fmt,
                                                              ...)
{
    int errnum = errno;
    va_list ap;

    va_start(ap, fmt);
    aix_vwarn(errnum, fmt, ap);
    va_end(ap);
}

__attribute__((format(printf, 1, 2))) static inline void warnx(const char *fmt,
                                                               ...)
{
    va_list ap;

    va_start(ap, fmt);
    aix_vwarn(0, fmt, ap);
    va_end(ap);
}

__attribute__((noreturn, format(printf, 2, 3))) static inline void
err(int status, const char *fmt, ...)
{
    int errnum = errno;
    va_list ap;

    va_start(ap, fmt);
    aix_vwarn(errnum, fmt, ap);
    va_end(ap);
    exit(status);
}

__attribute__((noreturn, format(printf, 2, 3))) static inline void
errx(int status, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    aix_vwarn(0, fmt, ap);
    va_end(ap);
    exit(status);
}

#endif /* COMMON_AIX_ERR_H */
