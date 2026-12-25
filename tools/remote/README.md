# tools/remote: the six-host matrix

Scripts that run design §9.6's host matrix from the Mac, reproducibly:
one tarball for every host, the same builds and tests everywhere, logs
and digests copied back, and the digests compared (G-det, §9.7).

    tools/remote/matrix.sh                      # all six hosts
    tools/remote/matrix.sh ubuntu ppc           # some of them
    tools/remote/report.sh DIR                  # re-report a run
    tools/remote/stop.sh xp                     # stop a host's run
    sh tools/remote/selftest.sh                 # the scripts' own tests

| File | Runs on | What |
|---|---|---|
| `matrix.sh` | the Mac | packs, copies, starts, polls, fetches, reports |
| `pack.sh` | the Mac | the tarball: `git archive` plus pre-converted JSON |
| `hosts.sh` | the Mac | the host table and the transport (ssh, scp) |
| `host.sh` | each host | builds and tests one host, writes `results/` |
| `report.sh` | the Mac | per-host summary, failures, digest comparison |
| `stop.sh` | the Mac | kills a host's host.sh, by the PID it recorded, and the processes under it |
| `selftest.sh` | the Mac, Linux | the scripts' own tests against a stub runner (CTest `remote/selftest`) |

Ctrl-C ends `matrix.sh` alone. The runs it has started go on, each on
its host, until `stop.sh` stops them. While a host is still starting its
run there is nothing to stop yet: `stop.sh` says so, with status 1.

## What a run does

1. **Pack** (`pack.sh`). `git archive` of the commit (`-r REV`, default
   HEAD; `-w` for the working tree's tracked files via `git stash
   create`, which leaves the stash list alone), the spec2 and spec3
   `.wast` trees (`-s`, `-t`; spec3 with `gc/` since M11) and `tests/wast`
   converted to JSON by the archived tree's own CMake rules (targets
   `swashm-spec2-json`, `swashm-spec3-json`, `swashm-wast-json`, so the
   2.0 and 3.0 wast2json flags are tests/CMakeLists.txt's, and the
   spec3 files `SWASHM_WASM_TOOLS_FILES` names, `tests/wast/types/`,
   `tests/wast/eh/` and `tests/wast/gc/` go through `wasm-tools
   json-from-wast`, so
   pack.sh needs both tools;
   a file a converter refuses is a skip stub, counted in `STAMP`),
   and these scripts, as one gzipped tarball. Every host gets the same
   JSON, so hosts without wast2json (the Windows hosts) need nothing
   more (§9.2, `SWASHM_SPEC2_JSON_DIR`, `SWASHM_SPEC3_JSON_DIR` and
   `SWASHM_WAST_JSON_DIR`), and the
   digests compare like with like. macOS tar is told to store no
   extended attributes, so GNU and busybox tar extract it quietly.
2. **Copy** with scp to the host's temporary directory
   (`swashm-remote-RUN.tgz`, RUN naming this run; the `ppc` profile's
   name is `swashm-remote-ppc`), then **start**: a short control script on
   the remote shell's stdin (never together with an archive) unpacks
   into `TMP/swashm-remote` (`ppc`: `TMP/swashm-remote-ppc`),
   deleting the previous run's tree, and starts `host.sh` detached.
   `host.sh` writes its own PID to `pid` first thing (busybox-w32's
   `$!` is a forkshell, not `host.sh`). A run still going there makes
   the start refuse (`busy`), and so does another start under way, which
   holds the directory `TMP/swashm-remote.start` until its `host.sh` is
   up. One left by a start that died counts for 15 minutes. The start
   deletes its tarball, and any that has lain there for a day because
   its own start never came.
   A start whose answer got lost with the connection is polled all the
   same, since `host.sh` may be up.
3. **Poll** every 30 s (XP: 120 s) for `DONE`; a host whose `host.sh`
   is gone without `DONE` is `dead`. A PID counts only while it is
   still `host.sh` (below). Only the poll's status line is read, so a
   login shell's noise on stderr (biron's `.profile`) doesn't hide it.
   Failed polls are retried (Wi-Fi stalls), up to a limit (`lost`) and
   a deadline (`timeout`), at which the run is stopped as `stop.sh`
   would. biron's start command, which stays open until `host.sh`
   ends, is held in the background under the same deadline. The file
   `run` in the work directory holds RUN: once another run has started
   there, this one is `lost`, rather than report the other's results.
4. **Fetch** `results/` and `host.log` as one tarball, by scp; a run
   whose results can't be fetched is `lost`.
5. **Report** (`report.sh`): every step of every host, the failures,
   and G-det. Only the hosts of this run count (`DIR/run`), so a
   reused `-o DIR` reports nothing stale, and a failed pack leaves no
   old tarball behind to test.

Results go to `$TMPDIR/swashm-matrix/STAMP` (or `-o DIR`): `matrix.log`,
`report.txt`, `STAMP` (the commit), and per host `status`,
`driver.log` and `results/` with `summary.tsv` (host, configuration,
step, ok/FAIL/skip, seconds, detail), `env.txt` (compilers, uname),
`progress`, and a log per configuration and step.

### Per host

For each configuration, compiler by build type (`-b`, default `Debug
Release`), `host.sh` runs:

| Step | What |
|---|---|
| conf, build | CMake + Ninja, `-DSWASHM_SPEC2_JSON_DIR`, `-DSWASHM_SPEC3_JSON_DIR`, `-DSWASHM_WAST_JSON_DIR`, `-DSWASHM_BENCH=ON` (not ppc); the build fails on any `warning:` |
| ctest | the whole CTest suite, gates included, `-j JOBS` |
| spec2 | `swashm-spectest` over all 148 files in one process, with `--expect-commands N --expect-passed N` (`-e`, default 52893) |
| plain | the same through `swashm-spectest-test --plain` |
| digest | `swashm-spectest $DIGEST` over the same files: the SHA-256 of its whole output |
| spec3, spec3-plain, spec3-digest | the same three over spec3's 258 files with `--level 3.0`, `-E` (default 63887; gc/ included from M11) |

`biron` has two configurations more, `gcc-v2` and `gcc-v3`, when the
build types include Release (`vecconfigs`): `-march=x86-64-v2` and `-v3`,
for the code that a plain x86-64 build leaves out (`pshufb`, SSE4.1's
rounding, AVX). They build only `swashm-unit` and `swashm-spectest`, and
run conf, build, unit, spec2, digest, spec3 and spec3-digest.

| Host | Profile | Configurations | Jobs | Notes |
|---|---|---|---|---|
| this Mac | `mac` | clang 23, GCC 16 (Homebrew) | 6 | runs in `$SWR_MACBASE` (default `$TMPDIR`) |
| Ubuntu VM 192.168.64.11 | `ubuntu` | gcc 15, clang 21 | 6 | |
| Windows 11 ARM64 VM 192.168.64.6 | `win` | w64devkit GCC 16 | 6 | x86-64 code under emulation |
| biron.local | `biron` | w64devkit GCC 16; its v2 and v3 builds | 12 | cmd.exe login: control scripts go to `w64devkit\bin\sh.exe -l -s` with w64devkit/bin first on PATH; the start command stays connected until host.sh ends |
| Ubuntu VM 192.168.64.11 | `ppc` | ppc32 GCC 15 cross, static | 6 | runners and CTests run under qemu-ppc; works in `/tmp/swashm-remote-ppc`, apart from the `ubuntu` row's `/tmp/swashm-remote`. rat.local is retired (M7): the same toolchain on the VM is about six times faster |
| XP laptop 192.168.1.106 | `xp` | w64devkit GCC 16, i686 | 1 | no CMake: compiles only the library, the test library, `unit`, `api`, `api-plain` and the two runners, with the flags of CMakeLists.txt and tests/CMakeLists.txt, and runs unit, api, api-plain, the runner self-test, the spec, plain and digest steps of both suites, and modes and spec3-modes (what CTest's spec2-strict-text, spec2-digest-MODE and their spec3 tests check elsewhere) |

The XP profile copies `swashm_flags`, `SWASHM_BASEFLAGS`, the API
tests' flags and the runners' link options (CRT-free, `-nostdlib++`)
by hand: when the CMake files change, `xpconfig` in host.sh changes
too. As with CMake, any `warning:` in its build log fails the build.

**PIDs on Windows.** The Windows hosts reuse PIDs soon, so a recorded
PID is only trusted while its process is still `host.sh`: in `ps -A
-o pid,etime,args` it shows `remote/host.sh` (busybox, on XP; macOS;
Linux), or, where busybox's `ps` cannot read a non-busybox process's
arguments (the win VM's and biron's `sh.exe` is "unabashed", a bash),
it is an `sh.exe` at least as old as the `pid` file, which a process
that took a dead `host.sh`'s PID can't be. `stop.sh` kills `host.sh`
and then every process under it as listed just before: on XP, `kill
-9` ends one process, and its children run on. Windows also keeps the
PID of a parent that has exited, so an old program, such as Explorer,
can seem to be a child of whatever has that PID now. A process older
than its parent is therefore not counted as under it.

**Scheduling.** The Mac and its two VMs share the Mac's cores with the
fuzz campaigns, so `mac`, `ubuntu`, `ppc` and `win` run one after another
with 6 jobs each; `biron` and `xp` run alongside them. Nothing here
starts, stops or restarts a VM: one that is down shows as
`unreachable`, and the user starts it from UTM.

**The rules of `~/.claude/test-hosts.md`** hold: scp only, and only the
small control scripts go to a remote shell's stdin (`host.sh` itself
reads `/dev/null`); all work under the host's temporary directory (home
directories stay clean); on the XP laptop nothing is stopped but the
PID the run recorded (`stop.sh`), and a session dropped by the Wi-Fi
doesn't kill the run, which was started detached.

### The digest (G-det)

`DIGEST` in host.sh (`-d` here) is the one setting: the runner's
arguments for the digest steps (spec3's after `--level 3.0`). The
default is §9.2's `--digest`, the
runner's per-file and total hashes of every command's outcome and
fuel. `-d none` skips the step; any other runner arguments may stand
in for a diagnosis (`-d -v`, as the m3 run below did). The runner's
exit status 77 means every file was unrunnable, and fails the step.

The step's digest is the SHA-256 of everything the runner prints,
with the files in one order (`LC_ALL=C sort`) and given by the same
relative paths on every host, and the output is kept gzipped
(`CONFIG.digest.out.gz`, `CONFIG.spec3-digest.out.gz`) so that a
mismatch can be diffed. `report.sh` judges G-det for spec2 and spec3
apart: a suite passes when every digest made of it, on every host and
configuration, is the same one, and every host that finished made
one; it fails when no digest of it was made at all (unless `-d
none`), so G-det never passes vacuously, and a run from before M6,
with no spec3 steps, fails its spec3 G-det. Hosts that were
unreachable are listed.

## Results on m6-runner (fbaec88), 2026-12-08

spec3's steps checked before tail calls and extended constants land:
the tarball from `pack.sh -r fbaec88` (4.95 MB; spec3 241 files, 7 skip
stubs) with `data`, `global`, `return_call` and `return_call_indirect`
removed from json/spec3 by hand, then `matrix.sh -k TGZ -b Release -E
50984 xp biron rat`; exit 0.

| Host | Status | Wall | Result |
|---|---|---|---|
| xp | done | 602 s | 13/13 steps; spec2 52,893 and spec3 50,984 both ways; modes `eb48a03ae5d0b094` (canon `89ef23981d16b0e7`), spec3-modes `30ab7eba4bdbfd07` (canon `990e93c171740126`), the Mac's |
| biron | done | 146 s | 9/9 steps; ctest 3343/3343 |
| rat | done | 1116 s | 9/9 steps; ctest 3322/3322 (ppc32 under QEMU) |

G-det spec2 `b4eb7053...` (as at M4) and spec3 `bec89f18...`, each one
digest over the three configurations. The VMs were stopped.

## Results on m4

The M4 gate (b4bb4ce; rat at e1d6f57), from design §17: matrix digest
`b4eb7053...` (runner digest `eb48a03ae5d0b094`) identical on mac,
ubuntu, win and rat, every configuration; biron and the XP laptop
were unreachable.

Round 1 (c30b9b7: m4's library with these scripts' fixes), with
biron and the XP laptop back: `matrix.sh -r c30b9b7 xp biron`.

| Host | Status | Wall | Result |
|---|---|---|---|
| biron | done | 235 s | Debug and Release, 0 warnings: 12/12 steps; ctest 1360/1360 each; spec2 52,893 both ways |
| xp | done | 830 s | Debug and Release, 0 warnings: 16/18 steps; unit 395,850, api and api-plain 511, self-test 180, spec2 52,893 both ways; `modes` fails on `--alloc` (below) |

G-det: digest `b4eb7053...` over all four configurations, the same as
the other four hosts' at the M4 gate. On XP every mode's total digest
matched (`eb48a03ae5d0b094`, canon `89ef23981d16b0e7`) but
`--alloc`'s: there `simd_align.wast` runs out of address space, 64
MiB reserved for each of its 46 memories in XP's 2 GiB, and 10
instantiations fail (open, owner runner).

The new PID handling was checked on the hosts themselves: XP's polls
saw the 14-minute run through to `done` (before, every XP run was
`dead` at the first poll), and `stop.sh xp` during a build killed
`host.sh` and the running `g++` and `cc1plus`, after which the
matrix reported `dead`. On the win VM and biron the PID check is the
`sh.exe`-and-age rule, checked there against a stand-in `host.sh`
and a bogus PID; on the win VM `killtree` stopped the stand-in and
its children.

## Results on m3 (6621df9), 2026-12-07 (historical)

`matrix.sh -d -v` (the stand-in digest: m3's runner has no `--digest`
yet, and exits 77 for it, which the default run records as skipped).
Started 02:32, finished 03:04 (32 minutes wall; packing 6 s, the
tarball 1.97 MB). The Mac was loaded by the fuzz campaigns throughout.

| Host | Status | Wall | Configurations | Result |
|---|---|---|---|---|
| mac | done | 572 s | clang 23.1.6, GCC 16.2.0; Debug, Release | 24/24 steps ok; ctest 383 (clang), 376 (GCC) |
| ubuntu | done | 769 s | gcc 15.2.0, clang 21.1.8; Debug, Release | 24/24 ok; ctest 375 (gcc), 382 (clang) |
| win | done | 353 s | w64devkit GCC 16.2.0; Debug, Release | 12/12 ok; ctest 376 |
| rat | done | 1922 s | ppc32 GCC 15.2.0 static, qemu-ppc; Debug, Release | 12/12 ok; ctest 364 |
| biron | unreachable | | | `biron.local` did not resolve (3 tries) |
| xp | unreachable | | | port 22 timed out (3 tries) |

Every configuration built with no warnings, passed all of its CTests,
and passed all 52,893 spec2 commands of the 148 files, optimized and
`--plain`, with no swaps. G-det (stand-in): one digest,
`75f290d1...bc42765`, over all 12 configurations of the four hosts
that ran.

Step times in seconds (build / ctest; spec2, plain and digest each
took 0-2 s on the native hosts):

| Configuration | build | ctest | spec2, plain, digest |
|---|---|---|---|
| mac clang-Debug | 199 | 217 | 0, 1, 0 |
| mac gcc-Debug | 27 | 15 | 1, 0, 0 |
| mac clang-Release | 23 | 14 | 1, 0, 0 |
| mac gcc-Release | 42 | 14 | 0, 0, 0 |
| ubuntu gcc-Debug | 49 | 15 | 0, 0, 0 |
| ubuntu clang-Debug | 133 | 73 | 1, 0, 0 |
| ubuntu gcc-Release | 90 | 10 | 0, 1, 0 |
| ubuntu clang-Release | 273 | 89 | 0, 0, 1 |
| win gcc-Debug | 72 | 63 | 1, 1, 2 |
| win gcc-Release | 90 | 60 | 1, 1, 1 |
| rat ppc-Debug | 331 | 687 | 34, 35, 33 |
| rat ppc-Release | 581 | 146 | 8, 11, 11 |

The first configuration on the Mac and the VMs pays for warming the
caches and the campaign's load, so the build times compare poorly
between configurations; rat's are its own.

**The XP profile, checked on the Windows ARM64 VM.** With the laptop
unreachable, `host.sh -b "Release Debug" -d -v xp` ran on the VM by
hand (x86-64 GCC 16, the same commands): both configurations built
warning-free (89 s and 64 s) and passed unit (395,853 checks), api
(340), the runner self-test (129) and spec2 both ways, with the same
digest. So the profile's commands and flags work under w64devkit's
busybox; the i686 toolchain and the laptop's speed remain untested.

**The default digest**, checked with `matrix.sh -b Release ubuntu`
(6 minutes): m3's runner exits 77 for `--digest`, both digest steps
are recorded as `skip`, everything else passes, report.sh says "no
digests" and the run exits 0.

**stop.sh**, as it was then, recorded `$!`, which on busybox-w32 is
the forkshell rather than `host.sh`: on the XP laptop that made a run
look dead and left `stop.sh` killing nothing. Fixed in M4 round 1
(above).
