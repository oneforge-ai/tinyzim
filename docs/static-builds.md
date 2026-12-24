# The static programs for Linux

A static program is one file. It needs no library, no package, and no
compiler on the system that runs it. "Build the programs" below tells how you
make the three files.

| File | System |
|------|--------|
| `tinyzim-<version>-linux-x86_64` | a PC or a server with a 64-bit Intel or AMD processor |
| `tinyzim-<version>-linux-aarch64` | a 64-bit ARM system, for example a Raspberry Pi 3, 4, or 5 with a 64-bit system |
| `tinyzim-<version>-linux-armv7` | a 32-bit ARM system with an ARMv7 processor and a floating-point unit (VFPv3), for example a Raspberry Pi 2 |

`uname -m` prints the type of your system: `x86_64`, `aarch64`, or `armv7l`.
There is no file for `armv6l`, for example the first Raspberry Pi and the
Raspberry Pi Zero.

## Check the file and run it

If you built the program yourself, you need only the last two commands. If you
got it with a file `SHA256SUMS`, put the two into one folder. This example is
for `aarch64` and version 0.1.0:

    sha256sum -c --ignore-missing SHA256SUMS
    chmod +x tinyzim-0.1.0-linux-aarch64
    ./tinyzim-0.1.0-linux-aarch64 info wikipedia.zim

The first command must print the name of the program and `OK`. Some small
systems have a `sha256sum` with no `--ignore-missing`. There, run
`sha256sum tinyzim-0.1.0-linux-aarch64`, and compare the result with the line
in `SHA256SUMS`.

[docs/tool.md](tool.md) tells about each command.

## What the tests ran on

**The ARM programs ran in QEMU, an emulator, and not on a device.** No test
ran on a Raspberry Pi, on a NAS, or on an e-reader. If you run a program on a
device, please tell us the result in an issue.

`tests/check-static.sh` compares each program with the normal x86-64 build of
`make tinyzim`. The output, the error text, and the exit code must be equal
in each run.

| Command | What it reads |
|---------|---------------|
| `tests/check-static.sh <folder>` | `info`, `ls`, `check`, `find-title`, and `find-article` on each file of `data/files.txt`, also the invalid files, and `cat` of each entry of `nons/small.zim` and `withns/small.zim` |
| `tests/check-static.sh <folder> large` | the same commands, with no `cat`, on the file of `data/files-large.txt` (364603062 bytes) |
| `tests/check-static.sh <folder> 4g` | `info`, `ls`, `find-title`, and `find-article` on two archives of more than 4 GiB that the test writes, and `cat` of their small entries |

The x86-64 program runs in containers of `debian:stable`, `alpine:latest`,
and `fedora:43` with no more packages. The ARM programs run in QEMU 11.1.4
with the processors `cortex-a53` (64-bit) and `cortex-a8` (32-bit). The
containers of these runs have no network. All runs passed on 2026-12-24.

No run of this script calls `extract`. `tests/check-extract.py`, the test of
[`extract`](extract.md), also passed with each of the three programs on
2026-12-24. The ARM programs ran in QEMU there too.

The script needs Docker, the packages of `docs/checks.md`, the test files
(`TINYZIM_DATA`, and `TINYZIM_DATA_LARGE` for `large`), and a network
connection for the images and for QEMU. The mode `4g` needs about 9 GB in
`$TMPDIR` on a file system that does not keep holes.

## The limit of the 32-bit program

`cat` keeps one full content in memory. The 32-bit program cannot do this for
a content of 2 GiB or more: `cat` of a content of 2.25 GiB ended with exit
code 2 and the text "out of memory". The size of the archive has no such
limit: the program read archives of more than 4 GiB.

## Build the programs

You need Docker, a network connection, and about 600 MB in `$TMPDIR`:

    scripts/build-static.sh <folder>

The script builds the three programs in a container of Alpine Linux 3.25. The
script holds the digest of the image. `clang` and `lld` build each program
with the static libraries of Alpine for its processor. The script prints the
packages of these libraries and the SHA-256 of each program.

Two runs of the script on 2026-12-24 gave the same SHA-256 for each program.
A later run can give a different SHA-256: the script gets the packages from
the package server of Alpine 3.25, and Alpine replaces a package when it
corrects a fault. Compare the printed packages first:

| Library in the program | Package on 2026-12-24 | Licence |
|------------------------|-----------------------|---------|
| musl, the C library | `musl-dev-1.2.6-r7` | MIT |
| libzstd | `zstd-static-1.6.0-r1` | BSD-3-Clause, or GPL-2.0 |
| liblzma | `xz-static-5.8.5-r0` | 0BSD |
| compiler-rt, the support functions of the compiler | `compiler-rt-23.1.6-r0` | Apache-2.0 with the LLVM exception |

A person who gives a program to other people must also give the licence texts
of `tinyzim`, musl, and libzstd.
