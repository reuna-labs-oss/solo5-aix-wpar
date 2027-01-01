# The Solo5 WPAR tender

`solo5-wpar` is a port of the [spt tender](../spt/) to AIX. It runs a
`solo5-spt` unikernel as an ordinary AIX process, normally inside a Workload
Partition (WPAR).

## Status

Tested on AIX 7.2 TL4 SP2 under QEMU (emulated POWER8), with
`tests/run-tests-aix.sh`. Not tested on real POWER hardware or on AIX 7.3.

## Confinement

The guest can make the seven system calls listed below and no others, on the
console and the devices it was given. On Linux, spt does this with seccomp. AIX
has no such filter, but `/proc` can stop a process on entry to chosen system
calls, so the tender splits in two (`wpar_confine.c`):

- The child becomes the guest. It closes all file descriptors other than those
  of the console and the devices, and gives up root if it has it, to become
  `nobody`.
- The parent has the child stopped on entry to every other system call, and
  kills it when that happens. It prints the number of the system call, and ends
  with `SIGSYS`. Otherwise it ends as the guest does.

The seven system calls do not involve the parent. In the emulated test system
they take 0.3 to 0.4 microseconds longer than without the filter.

This needs `/proc`, and no privileges. The tender does not start a guest that it
cannot confine. The file `solo5-wpar` must be readable, not just executable, for
the user running it.

### What was tested

On AIX 7.2, as an unprivileged user: every system call number up to 1200 other
than the seven, and ways to disguise a number. None of them returned to the
guest. The kernel ignores the upper 32 bits of a number, and so does the filter.
`tests/run-tests-aix.sh` has a guest try to create a file, and checks that it is
killed and that there is no file. That last part matters, as AIX completes the
system call of a process which is killed while it is stopped on entry to it.

### What is weaker than on Linux

- **Killing the tender with `SIGKILL`.** The kernel then kills the guest, but if
  the guest is stopped on entry to a system call at that very moment, it still
  makes that one call, as the user of the guest. It cannot be used to `fork()`.
  Stop the tender with `SIGTERM` instead: on that, `SIGHUP`, `SIGINT`,
  `SIGQUIT`, `SIGALRM`, `SIGUSR1` and `SIGUSR2` it aborts the call first.
- **The arguments of system calls are not checked**, only their numbers. The
  guest can read from the console if that is open for reading. It cannot extend
  the file behind a block device, unless the console is a file as well: both
  have the same size limit, so the tender does not set it then. With several
  block devices, the limit is the size of the largest.
- **Data is executable.** AIX does not enforce no-execute on mapped memory, not
  even with the `sedmgr -c request` flag. Data, heap and stack of the guest are
  executable, with or without `--x-exec-heap`. Read-only memory, including the
  code, *is* protected against writes. Code that is injected into a guest is
  confined like the rest of it.
- **Page 0 of every process is readable**, so reading through a NULL pointer
  returns data instead of crashing. Writing through one does crash.

Run the tender as an unprivileged user in a WPAR anyway.

## How it differs from spt

The differences are in `include/spt_abi.h`, under `SPT_ABI_AIX`.

**Memory.** AIX reserves the first three 256 MB segments of a process, so guest
memory starts at `0x30000000` and guests are linked at `0x30100000`. It must end
below the text of the tender at 4 GB, which limits `--mem` to 3328.

**System calls.** AIX assigns system call numbers when the kernel is built, so
they cannot be compiled into a guest. The kernel gives each process a descriptor
for every system call it imports, with an entry point and a number. The tender
copies those of the seven system calls a guest needs into `struct
spt_boot_info`, along with the address of `errno`:

| Solo5 operation | Linux              | AIX              |
|-----------------|--------------------|------------------|
| Console, net    | `read`, `write`    | `kread`, `kwrite` |
| Block           | `pread64`, `pwrite64` | `kpread`, `kpwrite` |
| Clocks          | `clock_gettime`    | `_clock_gettime` |
| Yield           | `epoll_pwait`, `timerfd_settime` | `_poll` |
| Exit            | `exit_group`       | `_exit`          |

**Yield.** `poll()` counts in milliseconds, so `solo5_yield()` may return up to
a millisecond late. It does not return early.

## Building

The tender and the guests need different compilers, as AIX executables are XCOFF
and unikernels are ELF.

The tender, with GCC on AIX (untested: so far it was compiled with
`clang --target=powerpc64-ibm-aix7.2.0.0` and linked with the AIX `ld`):

```sh
./configure.sh --disable-toolchain --disable-elftool
gmake
```

Guests, on another system, with GCC or Clang for big-endian ppc64 and the ELFv2
ABI:

```sh
TARGET_CC="clang --target=powerpc64-unknown-freebsd" \
TARGET_LD=ld.lld TARGET_OBJCOPY=llvm-objcopy ./configure.sh
make
```

Clang for `powerpc64-linux` does not work: it ignores
`-mstack-protector-guard=global`. `configure.sh` checks for this.

To test, copy `solo5-wpar`, `tests/run-tests-aix.sh` and the
`tests/*/*.spt` files to the AIX system and run

```sh
run-tests-aix.sh ./solo5-wpar DIRECTORY-WITH-SPT-FILES
```

## Networking

Each TAP interface has a device node, `/dev/tapN`. To create one and give the
host side an address:

```sh
mkdev -c adapter -s pseudo -t tapent
ifconfig tap0 inet 192.0.2.1 netmask 255.255.255.0 up
solo5-wpar --net:service0=tap0 -- unikernel.spt
```

- This needs the AIX Ethernet support (`devices.common.IBM.ethernet`), which is
  not installed on a system without an Ethernet adapter. Without it, `ifconfig`
  fails with "error calling entry point for /usr/lib/drivers/if_en".
- Opening `/dev/tapN` requires root or the `PV_NET_CNTL` privilege, and only one
  process can have it open.
- AIX takes the interface down when the device is closed. The tender brings it up
  again when it starts.
- The MTU cannot be more than 1500.

`--net:NAME=@N` uses the TAP device which is already open as file descriptor N,
so that whatever starts the tender can open it and the tender can run without
privileges. This is not tested on AIX.

## Storage

`--block:NAME=PATH` takes a regular file, whose size must be a multiple of the
sector size. Raw disks and logical volumes are untested: `lseek(SEEK_END)`,
which determines the capacity, may not work on them, in which case the tender
would have to use the `IOCINFO` ioctl.
