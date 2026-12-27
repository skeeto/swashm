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

    $ c++ -std=c++20 -O2 -fno-exceptions -fno-rtti -fno-math-errno \
          -pthread -o swashm-wasi wasi/main_posix.cpp src/swashm.cpp

## Usage

    swashm-wasi [OPTION]... FILE.wasm [ARG]...

| Option | Meaning |
|---|---|
| `-d HOST[::GUEST]` | mount the directory HOST at GUEST, read-write |
| `-r HOST[::GUEST]` | the same, read-only |
| `-e NAME[=VALUE]` | set an environment variable, or pass the host's NAME through |
| `-E` | pass the host's whole environment |
| `-f N` | fuel for the whole run (default unlimited) |
| `-p N` | cap on each memory, in 64 KiB pages, at least 1 |
| `-s N` | value stack bytes, at least 8 (default 1 MiB) |
| `-R N` | store region, in MiB (default 1024; 256 on 32-bit hosts) |
| `--dap` | be a debug adapter on the standard streams (see [Debugging](#debugging)) |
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
- Reading a directory on from the last entry gives each file that stays
  there once, whatever is made or removed meanwhile. Any other cookie, as
  for `seekdir`, is a place by number: it shifts when files before it come
  or go.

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
  only ever narrow. A file is opened for writing only if the program asks
  for `FD_WRITE` or truncates it. If not, it gets no right to allocate
  space or set the size, though Go asks for the latter even to read. A
  directory opened with the right to create files has the one to truncate
  them too, which Go forgets to ask for.
- **Standard streams** are for reading and writing, and no way around
  the mounts. A program can seek in one that is a file, as any program
  can, but not set its size or times. One opened to append, as `>>`
  does, takes writes only at its end: `fd_pwrite` is `ESPIPE`. One that
  is a directory gives its attributes, and can't be listed or changed.

What a mount does not protect against:
- Another process changing the host directories at the same time.
- On Windows, symlink creation takes a path, built from the directory
  handle's final path. Another process renaming that directory at the
  same moment could misplace the new link.
- Opening a FIFO blocks, as it would for any program.
- A mounted `/dev` or `/proc`, or a mount that holds one, leads to
  swashm-wasi itself:
  - On macOS, `/dev/fd` has its descriptors. A program can open a
    standard stream there, and the flags it sets on that one are the
    shell's too. If `/dev` isn't mounted read-only, it can also open the
    directory of a `-r` mount there, and change what's in it. What it
    opens there also shares its position with the original, and doesn't
    append though opened with `FDFLAGS_APPEND`. So a seek in one and a
    write to the other, or a seek and an appending write in one, let a file
    grow without fuel (`-f`) paying for it.
  - On Linux, `/proc/self` has its environment and its memory, which a
    program can write to if `/proc` isn't mounted read-only.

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

Fuel (`-f`) covers the host's work too, so no call does unbounded work for
free, unless another program had a hand in it (below) or a mount holds
macOS's `/dev` ([above](#mounts-are-airtight)). A WASI call costs a unit,
plus:
- a unit per 32 bytes of the paths and other strings that it takes or
  gives (a symlink's target; the arguments or variables, each with a NUL
  and 4 bytes of address), and of the buffers to read, write, list or
  fill, however much then comes;
- a unit per 32 bytes that a file gets and nobody writes: from its end to
  where a write begins, or to a larger size set by `fd_filestat_set_size`
  or `fd_allocate`. NTFS and FAT write them all, which can take seconds.
  Others, such as APFS and ext4, leave a hole. The price is the same, so a
  sparse file costs as much as a full one, even if the call then fails;
- a unit per iovec that it gets to, in steps of 1,024 and more, and per
  directory entry that `fd_readdir` passes over to get to its cookie;
- 2 units per subscription of `poll_oneoff`;
- 16 units per path component walked and per listing of a directory begun.

`path_symlink` pays for one path more, by which it looks up its target:
the new link's, but with the target in place of its last name.

A wait costs nothing: for a time or for input, or for the disk in a sync.

What else isn't paid for takes another program. On NTFS and exFAT, one may
have given a file its size without writing so much. The first write far
into it has the system fill it up to there, and pays only for its own
bytes. The same goes for a file that another program cuts short while the
guest has it open.

The first Ctrl-C stops the program at its next fuel slice, which also
cuts short a blocked read or sleep. A second Ctrl-C kills the process.

## Debugging

`swashm-wasi --dap` is a debug adapter: it speaks the [Debug Adapter
Protocol][dap] on its standard input and output, so editors that know DAP
can run a program under it. It debugs at the level of Wasm, through the
library's debug layer (`SWASHM_LOAD_DEBUG`). There are no source lines
or variables of C or Rust; DWARF is not read.

What it gives:
- **A listing as the source.** The program's code, one instruction per
  line, with a `(func $name ...)` header for each function and
  indentation by nesting. It is a virtual source named after the file
  (`prog.wasm.wat`), which the editor fetches from the adapter. Frames,
  breakpoints and steps address its lines. `disassemble` gives the same
  text by instruction. An `f64` constant shows 15 digits, and its bits
  too when those may not be enough: `f64.const 0.3 (;0x3fd3333333333334;)`.
- **Breakpoints** on a line of the listing, on a function (by its name
  in the name section, with or without `$`, an export's name, an index,
  or `func[N]`), and on an instruction by its module offset.
- **Exception breakpoints**, chosen by filter: `trap` (traps, stack
  exhaustion and failed allocations; on by default), `throw` (every Wasm
  exception thrown), `uncaught` (an exception with no handler waiting;
  on), and `fuel` (out of fuel; on).
- **Stepping** into, over and out, an instruction at a time whatever
  granularity is asked for, and **pause** of a running program.
- **Views while stopped**: the call stack, with each frame's offset as
  its instruction pointer; each frame's locals and operand stack; the
  globals and memories; the fuel; `readMemory` on `mem0`, `mem1`, ....
  Values show as decimal and hex, floats with their exact bits, v128 as
  lanes. A NaN other than the canonical one shows its payload, as
  `nan:0x200001`. A reference shows as its function's name, its `i31`
  value, or a word that tells objects apart until the program goes on.
- **Refueling.** `evaluate` takes `fuel`, `fuel = N`, `fuel += N` and
  `fuel = unlimited`, so a program stopped out of fuel can go on. Fuel
  can run out in a WASI call too (its bytes cost fuel): the stop is
  then in the call, whose frame has no locals or stack to show, and a
  step from it goes to the instruction after the call.
- **The program's output** as output events, its stdout and stderr
  apart, with invalid UTF-8 shown as U+FFFD. Its stdin is a file or
  nothing, since the adapter's own stdin carries the protocol.

Debugging only observes: apart from fuel, nothing changes the program.

The program and its settings come from the `launch` request:

| Argument | Meaning |
|---|---|
| `program` | the `.wasm` file |
| `args` | its arguments, strings |
| `mounts` | strings as for `-d`, `"HOST[::GUEST]"`, or objects `{"host", "guest", "readOnly"}` |
| `env` | an object of names and strings (`null` passes the host's value), or strings as for `-e` |
| `fuel` | fuel for the run (unlimited) |
| `stdin` | a file to read as its standard input (none) |
| `stopOnEntry` | stop before its first instruction, in the start function if it has one (with too little fuel to begin it, the fuel stop comes first) |
| `noDebug` | run it without debugging, at full speed: no stops, so requests that need one are refused and `pause` too, but `disconnect` and `terminate` end it within a few milliseconds |

An argument of another type is refused, and so are a mount with a member
that isn't one of the three, so that no misspelled `readOnly` mounts a
directory read-write, and a path or an argument with a NUL in it.

Options before `--dap` are defaults: `launch`'s mounts and variables add
to them, and its fuel replaces `-f`. A FILE.wasm and ARGs after `--dap`
are the default program, so `launch` may leave them out, or give other
`args` for it.

For [nvim-dap][], an adapter and a configuration:

```lua
local dap = require('dap')
dap.adapters.swashm = {
  type = 'executable',
  command = 'swashm-wasi',
  args = {'--dap'},
}
dap.configurations.wat = {
  {
    type = 'swashm',
    request = 'launch',
    name = 'swashm-wasi',
    program = function() return vim.fn.input('Wasm: ', '', 'file') end,
    mounts = {'.'},
    stopOnEntry = true,
  },
}
```

VS Code finds adapters through extensions. One with only a
`package.json` is enough: make a directory such as
`~/.vscode/extensions/swashm-dap`, with this file in it, and name the
adapter by its absolute path:

```json
{
  "name": "swashm-dap",
  "publisher": "local",
  "version": "0.0.1",
  "engines": {"vscode": "^1.75.0"},
  "contributes": {
    "breakpoints": [{"language": "wat"}],
    "debuggers": [{
      "type": "swashm",
      "label": "swashm-wasi",
      "program": "/path/to/swashm-wasi",
      "args": ["--dap"]
    }]
  }
}
```

Then a `launch.json` entry:

```json
{
  "type": "swashm",
  "request": "launch",
  "name": "swashm-wasi",
  "program": "${workspaceFolder}/prog.wasm",
  "mounts": ["${workspaceFolder}::/"],
  "stopOnEntry": true
}
```

A request's body is at most 64 KiB; a longer one ends the session, as
framing that can't be followed does, with a message on stderr: the
requests before it are answered up to the first that resumes the
program or waits for a stop it makes itself, then the program is
aborted. Names longer than 256 bytes are shown cut short, and control
characters in them as `?`, but breakpoints find functions by their whole
names. A signature shows about 128 bytes of its parameters and as much
of its results, some 30 of `i32` or 10 of `(ref null 0)`, then `...`.

Requests are answered in the order they come. One that needs a stopped
program (a view, a step, `continue`) waits for the next stop, and the
ones after it wait with it, unless a `pause` follows it with no
`continue` or step between, which makes that stop at once. (A
`continue` or step that comes while the program runs is such a
request: a `pause` after it stops the program.) Others, `evaluate`
among them, are answered while the program runs: it pauses at its next
instruction for them and goes on. So a script piped to the adapter
plays the same way every time. A request that comes during a long host
call (`poll_oneoff`) waits for the call to return.

The session:
- When the input ends while the program runs, the program runs to its
  end, so a script can end its input and let it finish. (A client that
  dies is noticed when the adapter next writes to it, or when the
  program ends.) When the input ends at a stop, the program is aborted.
- `disconnect` while the program runs aborts it at its next instruction.
- When the adapter can't write to its client, the client is gone: the
  program is aborted at its next instruction.
- `terminate` aborts it, as for an interrupt: exit status 130, or
  `STATUS_CONTROL_C_EXIT` on Windows.
- After the program ends, the adapter sends `exited` with the status (as
  in [Exit status](#exit-status)) and `terminated`, unless the session
  ended with it: the input's end at a stop, framing lost, or a client
  gone. It still answers requests until `disconnect` or the end of its
  input.

The adapter's own exit status is 0 unless it couldn't start.

## Platform notes

**Everywhere:**
- A file's descriptor with `FDFLAGS_APPEND` appends whichever call writes,
  as preview 1 defines the flag ("always appended to the file's end"):
  `fd_pwrite` ignores its offset and leaves the position alone. Linux's
  `pwrite` and wasmtime do the same, but some hosts write at the offset,
  as on macOS. Two exceptions, both [above](#mounts-are-airtight): files
  opened in macOS's `/dev/fd`, and on POSIX a standard stream that was
  opened to append, which refuses `fd_pwrite` with `ESPIPE`.

**POSIX:**
- SIGPIPE is ignored, so a write to a closed pipe is `EPIPE`.
- The descriptor limit is raised to the hard limit.
- **Syncs**: `fd_sync`, `fd_datasync`, and a write with `FDFLAGS_SYNC` or
  `DSYNC`, return once the data is on the disk. On macOS `fsync` may leave
  it in the drive's cache, where a power failure can lose it. So there
  swashm-wasi has the drive write its cache as well (`F_FULLFSYNC`), as
  native Go and Rust programs do. That takes some 4 ms on an SSD, where
  `fsync` alone takes 20 us. Where a volume can't do it, as over SMB,
  `fsync` has to be enough.
- **Standard streams** are shared with the shell and its other programs,
  and so are the system's `O_APPEND` and `O_NONBLOCK` on them. Those are
  never changed on descriptors 0 to 2. What the program sets there with
  `fd_fdstat_set_flags` is its own:
  - With `NONBLOCK`, a read or write that would wait is `EAGAIN`, and a
    long write takes what there is room for.
  - Without `NONBLOCK` it waits, even on a stream that another program
    left non-blocking.
  - With `APPEND`, a write to a file finds its end first, so another
    program's write can come between. A stream opened to append, as `>>`
    does, has no such gap, and its `APPEND` is always set.
- When a program closes its standard input or output, whoever has the
  other end sees it end at once. Standard error stays open until the end,
  for swashm-wasi's own messages.
- For `NONBLOCK`, swashm-wasi opens a terminal, FIFO or pipe a second
  time, to get a non-blocking mode that nobody shares. Some it can't:
  another user's stream, a pty's master, a pipe in packet mode, and on
  macOS any pipe and a FIFO whose name is gone. For those, and to write
  to a socket on macOS, it asks before each transfer whether the stream
  is ready. Then:
  - If another program takes the input or the room in the same moment,
    the transfer waits after all.
  - The stream can count as full up to 4 KiB early. On Linux, a pipe
    that gets longer writes than that can hold up to a third less.
  - On Linux, lines written to a terminal that is nearly full can wait.
  - On macOS, a pipe holds 16 KiB until a write makes it grow, to 64 at
    most. If the system has no memory left for that, the write waits.
  - On macOS, a FIFO's end isn't seen if another program read it before.
  - On macOS, a Unix socket never has room if its other end was shut down
    for reading but not closed, or has a receive buffer under 2 KiB.

**Windows:**
- **Names** are WTF-8 in the guest and UTF-16 to the system, so
  unpaired surrogates survive. Names Win32 can't use are `EINVAL`:
  - names containing `\ : * ? " < > |` or control characters;
  - names ending in a dot or a space;
  - DOS device names such as `CON`, `NUL`, `COM1` or `LPT9.txt`.

  Names are case-insensitive, as the file system is. A rename can change
  the case alone.
- **Files** are opened with full sharing. Deletes and renames use POSIX
  semantics where the file system supports them, so a file can be
  removed or replaced while it is open, or though it is marked read-only.
  A rename over an empty directory works, as POSIX says. But a directory
  can't be renamed while anything beneath it is open: `EACCES`. Nor can a
  read-only file that has another hard link be replaced before Windows 10
  1809.
- **Network shares** (SMB) have no POSIX semantics. On a mount there:
  - A file can't be replaced while any program has it open, nor if it is
    marked read-only and has another hard link: `EACCES`. All files then
    stay as they were.
  - What is removed while it is open is gone only when it is closed.
    Until then its directory lists it, to open it is `ENOENT`, and
    nothing else can take the name.
  - The server decides who may make symlinks. For others it is `EACCES`,
    whatever Developer Mode says. Those that are there work.
- **Syncs**: Windows flushes only what is open for writing. So for a
  file or directory that is open only for reading, `fd_sync` opens it a
  second time, to append, while it flushes. It does on a `-r` mount too,
  as what is there to flush may come from another program. That changes
  nothing, but a program that opens the file just then and denies others
  to write gets a sharing violation. If the second open is refused, as for
  a file marked read-only, `fd_sync` does nothing and succeeds.
- **Symlinks** come in a file kind and a directory kind. swashm-wasi
  picks the kind from what the target is, resolved within the mount.
  Creating one needs Developer Mode or the "Create symbolic links"
  privilege; without either it is `EPERM`. Junctions read as symlinks
  with absolute targets, so they are never followed.
  - The size of either is the length of the target as `path_readlink`
    gives it, in UTF-8, as on other systems. NTFS says 0.
- **Other reparse points** are opened through their drivers only when
  they stand for their own data: cloud files (OneDrive), deduplication,
  WOF compression, HSM and SIS. Any other kind, such as a container or
  ProjFS tree that could lead elsewhere, is `EACCES`.
- **Console streams** read and write UTF-16, converted at the boundary,
  and input lines end in LF rather than CRLF. A line beginning with
  Ctrl-Z is the end of input. Files and pipes are raw bytes.
- `NONBLOCK` is accepted and ignored.
- A stream opened with `>>` is a file like any other to a program, which
  can seek back and write over what it held.
- A standard stream that the program closes ends for others only when
  swashm-wasi exits.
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

## Embedding

Another program can embed the host. It includes a platform layer in one
of its files, with the entry point renamed, as `wasi/win32_test.cpp` and
`wasi/posix_test.cpp` do:

    #define mainCRTStartup hostmain         // main, for main_posix.cpp
    #include "wasi/main_win32.cpp"
    #undef mainCRTStartup

It then has all of `wasi/wasi.cpp`, whose comments are the reference.
None of it is an interface that stays the same from version to version.
The program makes an `Os` as the layer's entry point does. `newwasi`
makes a guest's state and opens its mounts, from an `Options`, which
`parseargs` makes of a command line. `definewasi` defines the WASI
functions in a linker, and `closewasi` closes what the guest left open.
In between, the program loads, links and calls as with any other host
functions (see [embedding.md](embedding.md)). Besides:

- The entry point sets up more than the `Os`. On Windows it makes
  `interruptevent`, without which a guest that sleeps in the system keeps a
  processor busy. On POSIX it ignores `SIGPIPE`, which otherwise ends the
  program when a guest writes to a FIFO that nobody reads any more.
- `newwasi` takes both its arenas for good, and doesn't copy what the
  `Options` point to, such as the arguments. `--dap` gives it 16 MiB of
  each. A call that runs out of scratch, as one with a long path can with
  less, ends the program.
- Before the program calls `_start`, it sets the `Wasi`'s `memory` to the
  instance's export `memory`.
- When the guest calls `proc_exit`, `swashm_call` returns `SWASHM_TRAP`,
  after a `SWASHM_EV_FAULT` for a debug hook. The `Wasi` has `exited` set
  then, and the status in `exitcode`. Before another call, clear `exited`.

`setup` and `start` do this for `swashm-wasi`, whose process runs one
program, so they keep no track of the memory they take.

The guest's standard streams are the process's, or the program's own if
`newwasi` is given a `Stdio`: one function that reads, writes and waits,
and that must not call the guest. The guest sees terminals then, and sleeps
in that function too. So the program can end any of these waits, with
`E_INTR`, which stops the exec where a debugger can show the guest at its
call. `swashm_resume` then makes the call again, which costs its fuel
again, and `swashm_abandon` ends it. A sleep that is resumed ends when it
was to, however long the guest was stopped. A call that opens, reads or
writes a FIFO in a mount still waits in the system. Without a `Stdio`, on
POSIX, the program's standard input or output becomes another name for
standard error once a guest closes it, and a stream that a guest sets to
`NONBLOCK` or `APPEND` stays so for the next one.

`wasi/listing.cpp` makes the listing that `--dap` shows, with the offset,
line and function of each instruction. It takes any module loaded with
`SWASHM_LOAD_DEBUG`, and with `SWASHM_LOAD_NAMES` for the functions' names,
whether or not that is a WASI program.

The host's types, such as `Str` and `Arena`, are global. If another file of
the program has others by those names, rename the host's as well. On
Windows the layer needs `ntdll` and `bcrypt` to link. It declares the
system's functions itself, so it can't be in one file with `windows.h`. It
also defines `memcpy`, `memmove`, `memset` and `memcmp`, which take the
place of a C runtime's unless they are renamed.

## Tests

With `SWASHM_TESTS` on (the default at top level) as well:

| Test | What |
|---|---|
| `wasi-unit` | the core on an in-memory platform that traps on any misuse: escapes, symlinks, paths, read-only mounts, rights, descriptors, standard streams (the host's and a `Stdio`'s), `fd_readdir`, the fuel for calls, options, DAP sessions, a listing |
| `wasi-stdio` | `wasi/stdio_test.cpp`: the standard streams' flags, rights, ends, waiting and Ctrl-C in a real process, over files, pipes, FIFOs, sockets and terminals whose other ends the test holds (not on Windows) |
| `wasi-posix` | `wasi/posix_test.cpp`: the POSIX layer called directly, on a system whose syncs can fail, and whose seeks are counted (not on Windows) |
| `wasi-win32` | `wasi/win32_test.cpp`: the Windows layer called directly, for what no program can set up (only on Windows) |
| `wasi-win32-share` | the renames of that test on a network share, `\\localhost\C$` for drive C. It is skipped where that can't be opened, as without an administrator's rights |
| `wasi-test/NAME` | `wasi/tests/NAME.json`: our own programs, in C and WAT, built by `wasi/tests/build.sh`, with the `.wasm` committed |
| `wasi-wasmtime/NAME` | the same programs under wasmtime, when it is installed (not on Windows), for the same results. Those it can't run, such as on a `-r` mount, pass at once |
| `wasi-dap/NAME` | `wasi/tests/dap/NAME.dap`: a DAP session played to `swashm-wasi --dap` through a real pipe, by `wasi/dap.cmake` |
| `wasi-suite/LANG/NAME` | the official [wasi-testsuite][] programs |

All of them have the label `wasi`, except that `wasi-wasmtime` and
`wasi-suite` have labels of their own. `wasi/spec.cmake` runs one program
as its JSON spec says. Each test gets a fresh copy of its files, so `ctest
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
from a dictionary of escapes, symlinks and loops. The standard streams are
pipes, a directory and two files, or a `Stdio`'s, by the input's length. It
runs under ASan and UBSan and checks every errno. It also checks that a call
has paid for all bytes that files got by it, and that no handle leaks.
`fuzz_dap` plays random DAP sessions on the same platform: requests from
templates with random arguments, and raw bodies and bytes. The programs
are the tests', or one of them with some bytes changed and random names,
and an allocation may fail. The platform checks the adapter's locking and
which thread does what, and the output must be well-framed JSON in order.

`wasi-unit`'s DAP tests run scripted sessions over the programs in
`wasi/tests/dap`, and match the messages sent against expected ones.

[wasi-testsuite]: https://github.com/WebAssembly/wasi-testsuite
[dap]: https://microsoft.github.io/debug-adapter-protocol/
[nvim-dap]: https://github.com/mfussenegger/nvim-dap
