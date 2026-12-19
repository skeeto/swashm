# swashm-wasi: running WASI programs

`swashm-wasi` runs WASI preview 1 commands, the `wasm32-wasip1` programs
that clang with wasi-libc, Rust, Zig, AssemblyScript and others build. It
loads the `.wasm`, links its `wasi_snapshot_preview1` imports to host
functions, and runs its `_start` export.

It is a program built on swashm's public API, like `tools/swashm-run.cpp`.
The library itself has no WASI in it and doesn't change for it. Linux,
macOS and Windows 10 and later are supported.

## Building

The host is off by default. Turn it on with `SWASHM_WASI`:

    $ cmake -B build -DSWASHM_WASI=ON
    $ cmake --build build --target swashm-wasi

The result is `build/wasi/swashm-wasi`. On Windows it is CRT-free and
imports only kernel32, ntdll and bcrypt. Without CMake, compile one
platform layer against the library:

    $ c++ -std=c++20 -O2 -fno-exceptions -fno-rtti -I. -o swashm-wasi \
          wasi/main_posix.cpp src/swashm.cpp

## Usage

    swashm-wasi [OPTION]... FILE.wasm [ARG]...

| Option | Meaning |
|---|---|
| `-d HOST[::GUEST]` | mount the directory HOST at GUEST, read-write |
| `-r HOST[::GUEST]` | the same, read-only |
| `-e NAME[=VALUE]` | set an environment variable, or pass the host's NAME through |
| `-E` | pass the host's whole environment |
| `-f N` | fuel for the whole run (default unlimited) |
| `-p N` | cap on each memory, in 64 KiB pages |
| `-s N` | value stack bytes, at least 8 (default 1 MiB) |
| `-R N` | store region, in MiB (default 1024; 256 on 32-bit hosts) |
| `--` | end of options |

Options come before FILE.wasm. Everything after it goes to the program.

What the program sees:
- `argv[0]` is FILE.wasm as given, followed by the ARGs.
- The environment is empty unless `-e` or `-E` adds to it. Later `-e`
  options replace earlier values of the same name.
- Descriptors 0, 1 and 2 are the host's standard input, output and
  error. Mounts follow from descriptor 3, in the order given.
- The working directory is `/`, as wasi-libc defines it. To make
  relative paths work, mount a directory at `/` or at `.`.

Examples:

    $ swashm-wasi prog.wasm --help
    $ swashm-wasi -d . prog.wasm input.txt
    $ swashm-wasi -d ./site::/ -r /usr/share/dict::/dict -e LANG=C prog.wasm

`::` separates the host path from the guest path, as it does in wasmtime,
because Windows paths contain `:`. GUEST defaults to HOST, with
backslashes turned into slashes.

## Mounts are airtight

A guest reaches host files only through its mounts, and never leaves a
mount by any path:

- **Resolution happens in swashm-wasi.** The system is never handed a
  guest path. Each name is opened relative to an open directory handle,
  without following links: `openat` with `O_NOFOLLOW` on POSIX, and
  `NtCreateFile` with `FILE_OPEN_REPARSE_POINT` on Windows. A renamed or
  replaced directory can't redirect a path midway.
- **`..` stops at the directory the call started from.** It goes back
  up the handles already opened and never past the first. Going further
  is `ENOTCAPABLE`.
- **Symlinks are read and followed by swashm-wasi**, within the same
  bounds. A symlink with an absolute target, and every Windows junction,
  is refused. More than 40 links in one path is `ELOOP`.
- **A guest may create a symlink with a relative target** that points
  outside its mount, as wasmtime allows. Following that link is refused
  like any other escape. An absolute target is `EPERM`.
- **A read-only mount (`-r`)** refuses every change with `EROFS`:
  writes, creation, truncation, renames, links, deletions and time
  changes.
- **Rights** are kept as preview 1 defines them. A descriptor's rights
  only ever narrow.

What a mount does not protect against:
- Another process changing the host directories at the same time.
- On Windows, symlink creation takes a path, built from the directory
  handle's final path. Another process renaming that directory at the
  same moment could misplace the new link.
- Opening a FIFO blocks, as it would for any program.

## Exit status

| Outcome | Status |
|---|---|
| `_start` returns | 0 |
| `proc_exit(n)` | n (POSIX keeps the low 8 bits) |
| A trap, uncaught exception, exhausted stack or region, or running out of fuel | 134 on POSIX, 3 on Windows (as `abort()` gives) |
| Ctrl-C | 130 on POSIX, `STATUS_CONTROL_C_EXIT` on Windows |
| swashm-wasi's own failure: usage, an unreadable file or mount, a load or link error, no `_start` | 125 |

A trap, interrupt or fuel exhaustion prints the status and a backtrace on
standard error, with function names when the module has a name section.

Fuel (`-f`) covers the host's work too: a WASI call costs a unit, plus a
unit per 32 bytes moved, per iovec examined, and 16 per path component
walked, so no single call does unbounded work for free.

The first Ctrl-C stops the program at its next fuel slice, which also
cuts short a blocked read or sleep. A second Ctrl-C kills the process.

## Platform notes

**POSIX:**
- SIGPIPE is ignored, so a write to a closed pipe is `EPIPE`.
- The descriptor limit is raised to the hard limit.
- `fd_fdstat_set_flags` with `NONBLOCK` on a standard stream also
  changes it for the parent process, as it would for a native program.

**Windows:**
- **Names** are WTF-8 in the guest and UTF-16 to the system, so
  unpaired surrogates survive. Names Win32 can't use are `EINVAL`:
  - names containing `\ : * ? " < > |` or control characters;
  - names ending in a dot or a space;
  - DOS device names such as `CON`, `NUL`, `COM1` or `LPT9.txt`.

  Names are case-insensitive, as the file system is.
- **Files** are opened with full sharing. Deletes and renames use POSIX
  semantics where the file system supports them, so a file can be
  removed or replaced while it is open. A rename over an empty directory
  works, as POSIX says.
- **Symlinks** come in a file kind and a directory kind. swashm-wasi
  picks the kind from what the target is, resolved within the mount.
  Creating one needs Developer Mode or the "Create symbolic links"
  privilege; without either it is `EPERM`. Junctions read as symlinks
  with absolute targets, so they are never followed.
- **Other reparse points** are opened through their drivers only when
  they stand for their own data: cloud files (OneDrive), deduplication,
  WOF compression, HSM and SIS. Any other kind, such as a container or
  ProjFS tree that could lead elsewhere, is `EACCES`.
- **Console streams** read and write UTF-16, converted at the boundary,
  and input lines end in LF rather than CRLF. A line beginning with
  Ctrl-Z is the end of input. Files and pipes are raw bytes.
- `NONBLOCK` is accepted and ignored.
- `poll_oneoff` counts files as always ready. It waits on the console
  for input, and checks pipes every 10 ms.

## Not supported

| What | Why |
|---|---|
| Sockets | wasip1 can't create any; `sock_*` give `EBADF` or `ENOTSOCK` |
| `proc_raise` | `ENOSYS` |
| `wasi_unstable` | the older snapshot, before preview 1 |
| wasip1-threads | swashm has no threads |
| wasip2 | needs the component model |
| Legacy exception handling | LLVM's default for C++ exceptions: build with `-fwasm-exceptions -mllvm -wasm-use-legacy-eh=false` |

A bad guest pointer is `EFAULT`, where wasmtime traps instead.

## Tests

With `SWASHM_TESTS` on (the default at top level) as well:

| Test | What |
|---|---|
| `wasi-unit` | the core on an in-memory platform that traps on any misuse: escapes, symlinks, paths, read-only mounts, rights, descriptors, `fd_readdir`, options |
| `wasi-test/NAME` | `wasi/tests/NAME.json`: our own programs, in C and WAT, built by `wasi/tests/build.sh`, with the `.wasm` committed |
| `wasi-wasmtime/NAME` | the same programs under wasmtime, when it is installed (not on Windows), for the same results |
| `wasi-suite/LANG/NAME` | the official [wasi-testsuite][] programs |

All of them have the label `wasi` except the last two, which have
`wasi-wasmtime` and `wasi-suite`. `wasi/spec.cmake` runs one program as
its JSON spec says. Each test gets a fresh copy of its files, so `ctest
-j` is safe.

The official suite is not vendored. Fetch its wasip1 programs from the
`prod/testsuite-base` branch and name the checkout:

    $ git clone --depth 1 --filter=blob:none --sparse -b prod/testsuite-base \
          https://github.com/WebAssembly/wasi-testsuite upstream/wasi-testsuite
    $ git -C upstream/wasi-testsuite sparse-checkout set \
          tests/assemblyscript/testsuite/wasm32-wasip1 \
          tests/c/testsuite/wasm32-wasip1 tests/rust/testsuite/wasm32-wasip1
    $ cmake -B build -DSWASHM_WASI=ON \
          -DSWASHM_WASI_TESTSUITE=$PWD/upstream/wasi-testsuite

It was checked at commit `de056c6` (72 programs: 46 Rust, 14 C, 12
AssemblyScript). All 72 pass on macOS, Linux (including big-endian ppc32)
and Windows. On Windows, 7 of them create symlinks, and they fail without
Developer Mode or the privilege.

`fuzz_wasi`, built when `SWASHM_FUZZ` is also on, makes random calls of
the 46 functions on the in-memory platform. Its arguments are often names
from a dictionary of escapes, symlinks and loops. It runs under ASan and
UBSan and checks every errno, and it checks that no handle leaks.

[wasi-testsuite]: https://github.com/WebAssembly/wasi-testsuite
