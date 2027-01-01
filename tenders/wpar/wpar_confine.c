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
 * wpar_confine.c: Confines the guest to the system calls it needs.
 *
 * AIX has no seccomp, but /proc can stop a process on entry to chosen system
 * calls. The tender forks: the child becomes the guest, and the parent has it
 * stopped on all system calls other than those in spt_boot_info.sys[], and
 * kills it when that happens. The calls that are allowed do not involve the
 * parent.
 *
 * A process which is killed while stopped on entry to a system call still makes
 * that call before it dies. Aborting the call first is not enough, as the guest
 * then runs and can make another. Hence guest_kill() aborts the call, has the
 * guest stop again before it returns to user mode, and only then kills it.
 *
 * If the parent itself is killed, the kernel kills the guest (PR_KLC), but
 * without these precautions; see WPAR.md, "Confinement".
 */

#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/procfs.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "wpar.h"

/* The system calls themselves, see wpar_core.c. */
extern ssize_t kread(int, void *, size_t);
extern ssize_t kwrite(int, const void *, size_t);

/* The user and group "nobody". */
#define NOBODY ((uid_t)(-2))

/*
 * Cover 8192 system calls. AIX 7.2 has about 1100, and a call with a number it
 * does not know kills the caller with SIGILL.
 */
#define SYSSET_WORDS 128

struct sysset_msg {
    uint64_t size;
    uint64_t set[SYSSET_WORDS];
};

static pid_t guest;
static int guest_ctl = -1;
static int guest_status = -1;

/*
 * Write one control message: an int, directly followed by its operand.
 */
static int ctl(int cmd, const void *arg, size_t arg_size)
{
    uint8_t msg[sizeof(cmd) + sizeof(struct sysset_msg)];

    memcpy(msg, &cmd, sizeof cmd);
    if (arg_size != 0)
        memcpy(msg + sizeof cmd, arg, arg_size);
    size_t size = sizeof cmd + arg_size;
    return write(guest_ctl, msg, size) == (ssize_t)size ? 0 : -1;
}

static int ctl_flags(int cmd, int flags)
{
    return ctl(cmd, &flags, sizeof flags);
}

/*
 * Returns the number of the system call which the guest is stopped on entry to,
 * 0 if it is stopped for another reason, or -1 if it is not stopped.
 */
static int guest_stopped_in(void)
{
    pstatus_t st;

    if (pread(guest_status, &st, sizeof st, 0) != (ssize_t)sizeof st)
        return -1;
    if (!(st.pr_lwp.pr_flags & PR_ISTOP))
        return -1;
    return st.pr_lwp.pr_why == PR_SYSENTRY ? st.pr_lwp.pr_what : 0;
}

/*
 * Kill the guest without letting it make a system call that it is stopped on
 * entry to. Called from a signal handler as well, possibly interrupting itself,
 * so all of this can be repeated. Errors mean that the guest is gone.
 */
static void guest_kill(void)
{
    if (ctl(PCSTOP, NULL, 0) == 0 && guest_stopped_in() > 0) {
        ctl_flags(PCRUN, PRSABORT | PRSTOP);
        ctl(PCWSTOP, NULL, 0);
    }
    kill(guest, SIGKILL);
}

/*
 * End like the guest did, so that the parent is no different from it to whoever
 * is waiting for the tender.
 */
static void die_of_signal(int sig) __attribute__((noreturn));
static void die_of_signal(int sig)
{
    struct rlimit no_core = {0, 0};
    setrlimit(RLIMIT_CORE, &no_core);

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, NULL);
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, sig);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    kill(getpid(), sig);
    for (;;)
        _exit(128 + sig);
}

static void handle_signal(int sig)
{
    guest_kill();
    /*
     * Its devices are free once it is gone.
     */
    waitpid(guest, NULL, 0);
    die_of_signal(sig);
}

static void setup_signals(void)
{
    static const int sigs[] = {SIGHUP,  SIGINT,  SIGQUIT, SIGTERM,
                               SIGALRM, SIGUSR1, SIGUSR2};
    struct sigaction sa, old;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = handle_signal;
    sigfillset(&sa.sa_mask);
    for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++) {
        if (sigaction(sigs[i], NULL, &old) == 0 && old.sa_handler == SIG_IGN)
            continue;
        if (sigaction(sigs[i], &sa, NULL) == -1)
            err(1, "sigaction");
    }
}

static void supervise(void) __attribute__((noreturn));
static void supervise(void)
{
    int status;

    for (;;) {
        int rc = ctl(PCWSTOP, NULL, 0);
        int nr = rc == 0 ? guest_stopped_in() : -1;
        if (nr >= 0) {
            guest_kill();
            while (waitpid(guest, &status, 0) == -1 && errno == EINTR)
                ;
            if (nr > 0)
                warnx("Guest killed: system call %d is not allowed", nr);
            else
                warnx("Guest killed: stopped for an unknown reason");
            die_of_signal(SIGSYS);
        }

        if (rc == -1 && errno == EINTR)
            continue;

        /*
         * The guest has exited, or is about to. Should it make another system
         * call instead, it stays stopped.
         */
        pid_t pid = waitpid(guest, &status, 0);
        if (pid == -1 && errno == EINTR)
            continue;
        if (pid == -1)
            err(1, "waitpid");
        if (WIFSIGNALED(status))
            die_of_signal(WTERMSIG(status));
        _exit(WEXITSTATUS(status));
    }
}

static bool is_guest_fd(const struct mft *mft, int fd)
{
    for (unsigned i = 0; i != mft->entries; i++)
        if (mft->e[i].attached && mft->e[i].b.hostfd == fd)
            return true;
    return fd == STDOUT_FILENO;
}

static void set_limit(int resource, rlim_t limit)
{
    struct rlimit rl = {limit, limit};
    if (setrlimit(resource, &rl) == -1)
        err(1, "setrlimit");
}

/*
 * In the process of the guest: give up everything the guest has no use for.
 */
static void drop(const struct mft *mft, int ready_fd)
{
    /*
     * The guest can use its system calls on any file descriptor, so leave it
     * only the console and its devices, and (ready_fd), which the parent
     * closes.
     */
    int last = ready_fd;
    uint64_t capacity = 0;
    for (unsigned i = 0; i != mft->entries; i++) {
        if (!mft->e[i].attached)
            continue;
        if (mft->e[i].b.hostfd > last)
            last = mft->e[i].b.hostfd;
        if (mft->e[i].type == MFT_DEV_BLOCK_BASIC &&
            mft->e[i].u.block_basic.capacity > capacity)
            capacity = mft->e[i].u.block_basic.capacity;
    }
    for (int fd = 0; fd < last; fd++)
        if (fd != ready_fd && !is_guest_fd(mft, fd))
            close(fd);
    fcntl(last + 1, F_CLOSEM, 0);

    /*
     * Do not let the guest extend the files behind its block devices. This
     * applies to the console as well, so not if that goes to a file.
     */
    struct stat st;
    if (capacity != 0 &&
        !(fstat(STDOUT_FILENO, &st) == 0 && S_ISREG(st.st_mode)))
        set_limit(RLIMIT_FSIZE, capacity);

    /*
     * The one system call that the guest may get to make if the parent is
     * killed must not be a fork(), as the new process would not be confined.
     */
    set_limit(RLIMIT_NPROC, 0);

    /*
     * Signals are for the parent to handle: one that kills the guest directly
     * could let through a system call as well. The guest itself can only cause
     * the ones left out here.
     */
    sigset_t set;
    sigfillset(&set);
    sigdelset(&set, SIGILL);
    sigdelset(&set, SIGTRAP);
    sigdelset(&set, SIGFPE);
    sigdelset(&set, SIGBUS);
    sigdelset(&set, SIGSEGV);
    sigdelset(&set, SIGSYS);
    sigdelset(&set, SIGPIPE);
    sigprocmask(SIG_SETMASK, &set, NULL);

    /*
     * Root may be needed to open the devices, but not to use them. The limit on
     * processes does not apply to root either.
     */
    if (geteuid() == 0) {
        gid_t gid = NOBODY;
        if (setgroups(1, &gid) == -1 || setgid(NOBODY) == -1 ||
            setuid(NOBODY) == -1)
            err(1, "Cannot give up root");
    }
}

/*
 * From here on this is two processes. Returns only in the one of the guest, and
 * only once it is confined. The caller must not make any more system calls.
 */
void wpar_confine(const struct wpar *w, const struct mft *mft)
{
    struct sysset_msg allowed;
    int ready[2]; /* [0] is for the guest, [1] for the parent */
    char path[64], c;

    /*
     * Work out the set first. Bits are numbered from 1, see procfs.h, and only
     * the lower half of (number) is the system call number of this process.
     */
    allowed.size = SYSSET_WORDS;
    prfillsysset(&allowed);
    for (int i = 0; i < SPT_AIX_SYS_MAX; i++) {
        uint32_t nr = w->bi->sys[i].number;
        if (nr == 0 || nr > SYSSET_WORDS * 64)
            errx(1, "Unexpected system call number: %u", nr);
        prdelsysset(&allowed, nr);
    }

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, ready) == -1)
        err(1, "socketpair");
    fflush(NULL);
    guest = fork();
    if (guest == -1)
        err(1, "fork");
    if (guest == 0) {
        drop(mft, ready[0]);
        /*
         * Once the parent knows we are ready, it can confine us at any time.
         */
        if (kwrite(ready[0], "", 1) != 1 || kread(ready[0], &c, 1) != 1)
            _exit(1); /* The parent has given up, and said why */
        return;
    }
    close(ready[0]);

    snprintf(path, sizeof path, "/proc/%d/ctl", (int)guest);
    guest_ctl = open(path, O_WRONLY | O_EXCL);
    if (guest_ctl == -1)
        err(1, "Cannot confine the guest: %s", path);
    setup_signals();
    snprintf(path, sizeof path, "/proc/%d/status", (int)guest);
    guest_status = open(path, O_RDONLY);
    if (guest_status == -1)
        err(1, "Cannot confine the guest: %s", path);

    if (read(ready[1], &c, 1) != 1)
        errx(1, "Cannot start the guest"); /* It has said why */
    if (ctl_flags(PCSET, PR_KLC) == -1 ||
        ctl(PCSENTRY, &allowed, sizeof allowed) == -1)
        err(1, "Cannot confine the guest");

    if (write(ready[1], "", 1) != 1)
        err(1, "Cannot start the guest");
    close(ready[1]);

    supervise();
}
