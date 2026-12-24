# bench/run.py: the benchmark harness (design §10.1): swashm against wasm3
#
#   uv run --no-project python bench/run.py [options] [KERNEL...]
#
# Builds swashm-bench (Release, -O2) and wasm3 (out of tree, from the
# read-only ~/src/wasm3, with -Dd_m3GuardedMemory=0 for explicit bounds
# checks, IN §4.14) under build/bench/, plus each kernel natively. Then
# runs every kernel of bench/kernels/kernels.txt (or those named) at its
# benchmark n, takes the best of --reps CPU times (user+sys of the child
# process, so one load and process start count for both engines: since
# M5 swashm-bench gets --loads 1, as wasm3 loads once, where before its
# 20 ms load loop counted too; --loads 0 restores that), checks
# every checksum modulo 2^32 against the native one recorded in
# kernels.txt, and prints a table with the swashm / wasm3 and swashm /
# native ratios and geometric means, then the verdict on the M2 target
# (geomean <= 1.5x, no kernel above 2x; --target picks M5's).
#
# SIMD kernels (simd and simdmix, marked "*" in the table) are built with
# -msimd128: simd is plain C that clang vectorizes, simdmix intrinsics
# for ops that simd lacks (saturating bytes, min, max, rounding).
# wasm3 has no SIMD, so they run on swashm and natively only: their
# wasm3 cells read "n/a", and they are left out of every geomean and of
# the target, which stay over the G-perf set, the ten kernels of IN
# §4.14, comparable with baseline.md. Since M3 swashm runs them, and a
# failure on one counts like any other.
#
# hostcall (M5, marked "+") imports env.hostfn: swashm-bench supplies
# it, and so does bench/wasm3host.c, a wasm3 runner that run.py builds
# on wasm3's libm3.a, standing in for wasm3's CLI on this kernel alone.
# It reports its swashm / wasm3 ratio but stays outside the geomeans and
# the target, like simd, so that they remain comparable with earlier
# milestones.
#
# tailcall (M6, marked "^") is built with -mtail-call: mutual recursion
# through return_call. wasm3 runs it (~/src/wasm3 has tail calls), and
# like hostcall it reports its ratio outside the geomeans and the target.
# Its CTest, bench/tailcall, checks its smoke checksum like the others'.
#
# throw (M10, marked "!") is throw.wat, hand-written (C has no Wasm
# exceptions), assembled by wasm-tools; throw.c is its native reference.
# wasm3 has no exception handling, so like simd it runs on swashm and
# natively only, outside the geomeans and the target, and wabt cannot
# check it. Its CTest, bench/throw, checks its smoke checksum. Until
# master has exceptions, --cost master leaves it out: master's build
# skips it (a MALFORMED load), so the row reads n/a and nothing judges it.
#
# selfload (after 0.5.0, marked "~") is swashm itself, built for wasm32
# with no SIMD: it loads a module of 50 KB, embedded in it, n times. It is
# selfload.cpp, C++, which includes src/swashm.cpp. selfload.wasm (0.4 MB)
# is a snapshot of src/ and needn't follow it, so the native build, made
# from src/ as it is, may return another checksum, which counts as no
# failure; every other arm runs the .wasm and must match kernels.txt.
# --build-kernels selfload takes a new snapshot: its checksums change
# with the translator's output, and its times aren't comparable with the
# old one's. Like hostcall it reports its ratios outside the geomeans and
# the target. Its CTest, bench/selfload, checks its smoke checksum.
#
# The GC kernels (M11, marked "%"; design §11.8's benchmarks) are
# hand-written .wat (C has no Wasm GC) assembled by wasm-tools, each
# with a linear-memory twin <name>_lin (marked "=") doing the same work
# on offsets in a memory, and one native reference, <name>.c, for both,
# so a kernel and its twin share n and checksums. wasm3 runs the twins
# only. They are timed by --gc, not by default (name them to time them
# against the engines): it keeps the comparison and the cost sessions
# as they were. Their CTests, bench/gc_*, check smoke checksums; until
# the library implements GC a GC kernel's load is refused (an
# implementation limit), so those fail, the twins pass.
#
# Modes besides the comparison (design §10.2's M5 targets). An option
# that the mode doesn't read is a usage error:
#
#   --cost fuel       swashm against a benchmark-only build without fuel
#                     charges (-DSWASHM_BENCH_NOFUEL): fuel's cost per
#                     kernel (target: geomean <= 3%, none above 10%)
#   --cost slice      the default fuel slice against an unlimited one
#                     (--slice 2^62): the slice's cost (target <= 2%)
#   --cost O0         an -O0 build against -O2 (target: within 5x)
#   --cost debug      the debug translation (swashm-bench --debug,
#                     SWASHM_LOAD_DEBUG: plain, with a probe before each
#                     instruction and no hook) against the default: what
#                     debugging costs (M14, design §7.10; no target)
#   --cost master     this tree's default build against --against DIR's,
#                     a checkout of master, for the regression gate of
#                     design §10.3: the geomean at most 3% slower.
#                     Ratios are printed and judged to 4 decimals. One
#                     run is one session, and the gate takes three
#   --sessions F...   judge that gate on three saved --cost master
#                     outputs, one session per file: each session's
#                     geomean at most 1.03x, and each kernel's median
#                     over them at most 1.10x, where one above 1.05x is
#                     named as a watch item. No verdict unless the files
#                     are three distinct sessions (files, "# session:"
#                     ids and rows all differ), each best of 11 at
#                     niceness 0, of one compiler ("built by", host
#                     included) and one candidate against one master:
#                     the "# candidate:" and "# master:" lines name
#                     each tree's commit and a hash of the sources
#                     built, which must agree between sessions, and
#                     differ between the two (outputs without them get
#                     no verdict). Times nothing
#   --gc              each GC kernel named (all by default) against its
#                     twin on swashm, alternating, best of --reps (11
#                     for the verdict, design §11.8): the field-access
#                     kernels (gc_listseq, gc_listperm, gc_tree, gc_aos,
#                     gc_array) must each run within 1.30x of their
#                     twins under clang on the M4; gc_alloc, gc_cast,
#                     gc_refs and gc_young are reported. With
#                     --host, the same on the pinned host's g++ build.
#                     With --against DIR (M12), also each GC kernel on
#                     DIR's build, a checkout of master, alternating
#                     with the other two: the allocation kernels
#                     (gc_alloc, gc_tree, gc_young) must improve on
#                     master, their geomean of candidate / master at
#                     most 0.85, and no access kernel (gc_listseq,
#                     gc_listperm, gc_aos, gc_array, gc_cast, gc_refs)
#                     may be more than 3% slower, each at most 1.03,
#                     under clang on the M4 (design §11.8, §12.2).
#                     --gcyoung B passes swashm_Config.gcyoung to the
#                     candidate's swashm-bench alone (master has no
#                     young generation)
#   --load            load time over a ladder of smith-made modules from
#                     about 1 KB to big.wasm's 10 MB (bench/bigwasm.cpp):
#                     ns per byte, linear within 2x, and MB/s on big
#                     (target >= 10); bench/vshare.py has the verifier's
#                     share
#
# Each cost mode times two swashm builds or settings with the engines'
# alternation, best of --reps each, and prints variant / base per kernel
# (every kernel, simd, hostcall and tailcall included) with the geomean
# over the G-perf set and the verdict over all kernels. On the M4 the
# fuel cost per kernel is judged at --reps 61 (design §10.1): at best of
# 15 the nofuel arm's best moves by 10-30% on hostcall and about 3% on
# vm, as much as the 10% margin, and a larger n does not steady it.
#
# Verdicts: a target's geomean test is judged only when all ten G-perf
# kernels ran (naming fewer judges "every kernel" alone, and says so),
# and a kernel that failed in either arm or engine, simd and hostcall
# included, fails the verdict. --cost and --sessions count the kernels
# that a run without names would have timed and this one didn't.
#
# Remote Windows host (§10.1's pinning on biron.local):
#
#   --host HOST       run the comparison on HOST, a Windows machine with
#                     w64devkit, reached by ssh and scp:
#                     copies src/, swashm.h, bench/ and wasm3's sources
#                     (from --wasm3-src) there, builds swashm-bench with
#                     g++ -O2, wasm3 as its CMake Release does (gcc -O3
#                     -march=native, d_m3GuardedMemory=0), wasm3host, the
#                     natives and bench/wintime.c, then times each run
#                     with wintime pinned to logical processor --pin
#                     (ProcessorAffinity; 2, a P-core on the i9-12900).
#                     Times are wall seconds of the pinned process, best
#                     of --reps.
#                     With --cost, the same staging builds only the
#                     swashm-bench variants the mode needs (g++ -O2, and
#                     the same plus -DSWASHM_BENCH_NOFUEL, or -O0), and
#                     the two arms alternate run by run, each run pinned
#                     to --pin. With --load, the ladder's modules are
#                     made here and copied, and each swashm-bench
#                     --load-only runs pinned. Before staging, before
#                     timing and again after, run.py lists the host's
#                     wintime.exe processes (tasklist) and every process
#                     pinned to fewer than all processors, and stops if
#                     one holds --pin or its hyper-threading sibling
#                     (--pin ^ 1), or if it gets no such list: two
#                     pinned benchmarks would share the core unseen.
#                     The header samples the host's CPU load three
#                     times, 3 s apart after staging, and warns when it
#                     reads none or every one read is above 10%
#                     bench/vshare.py --host measures the verifier's
#                     share the same way
#                     With --cost master, DIR's src/, swashm.h and
#                     bench/swashm-bench.cpp go too, as master/, built
#                     the same way into swashm-bench-master.exe
#   --pin CPU         the logical processor for --host (2; on the
#                     i9-12900, 0-15 are the P-cores' threads)
#   --remote-dir D    the staging directory under the host's %TMP%
#                     (swashm-bench): a name, not a path. It is deleted
#                     first, so two runs at once need one each
#
#   --build-kernels   rebuild bench/kernels/*.wasm and kernels.txt (needs
#                     a wasm32 clang and wasm-ld) instead of timing; with
#                     wabt installed, wasm-validate checks each for 2.0
#                     (without SIMD, or for a SIMD kernel that it does
#                     use SIMD) and wasm-interp checks its smoke checksum.
#                     throw needs wasm-tools, which assembles throw.wat
#                     and checks that it is 2.0 plus exceptions, using
#                     them; the GC kernels and twins need it too: a GC
#                     kernel must be 2.0 plus GC, using it (and with
#                     wasmtime installed, its smoke checksum is
#                     checked), a twin 2.0 (wabt checks it as above)
#   --wasm-cc CC      the wasm32 clang (Homebrew clang when present)
#   --reps N          best of N runs per engine and kernel (5; 61 for
#                     the per-kernel fuel cost on the M4, as above)
#   --cc, --cxx       compilers for wasm3 and the natives, and for
#                     swashm (Homebrew clang when present)
#   --wasm3-cc CC     a different compiler for wasm3
#   --build-dir DIR   build tree (build/bench). A tree keeps the compiler
#                     and sources it was configured with: run.py stops if
#                     --cxx or --cc names another compiler, or the same
#                     one upgraded since, or --against or this checkout
#                     other sources, so give each compiler and checkout
#                     its own
#   --swashm PATH     use this swashm-bench instead of building one, e.g.
#                     swashm-bench-test with --swashm-args=--plain. Not
#                     with --cost or --against, which build their arms
#   --swashm-args S   extra arguments for swashm-bench (--fuel, --slice)
#   --loads N         swashm-bench's --loads in timed runs (1, one load
#                     like wasm3); 0 for its own 20 ms of loads, the
#                     method before M5, for comparison with old results.
#                     Not with --load, which times 20 ms means
#   --wasm3 PATH      use this wasm3 instead of building one
#   --only ENGINE     time one engine: swashm, wasm3 or native
#   --nice N          raise this process's niceness first (children
#                     inherit it); lowering it needs root
#   --markdown        print the table as Markdown
#   --target M2|M5    which §10.2 target the comparison judges (M2)
#   --wasm3-src DIR   wasm3's sources (~/src/wasm3, read-only)
#
# Exit status: 0 when every run succeeded with the right checksum, else
# 1 (the verdict on the target is printed, not part of the status); 2
# on a build or usage error. --self-test checks the verdicts and the
# build-tree check on made-up data, and the bench sources' 80 columns
# (CTest bench/run.py).
#
# macOS cannot pin a process to a core, so results need an idle machine
# (§10.1); the best of N filters out most interference from processes at
# lower priority, such as a background fuzz campaign, and the header
# prints the load average so a noisy run shows. Linux: run under taskset.
# A/B between two swashm builds: --swashm each in turn with the same
# --reps, alternating the two runs, and keep each one's best.
#
# This is free and unencumbered software released into the public domain.
import argparse
import functools
import glob
import hashlib
import math
import os
import re
import shutil
import subprocess
import sys
import tarfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
KDIR = os.path.join(HERE, "kernels")

# Kernel, benchmark n (0.08-1.4 s under wasm3 on the M4, IN §1.13), and
# smoke n (milliseconds, for the bench/<kernel> CTests). simd, which
# wasm3 cannot run, is sized by its native time instead, 0.04 s, inside
# the others' native range (0.02-0.2 s). wabt's wasm-interp takes 24 s
# on it, against about 37 s on nbody, so an interpreter's time should
# land in the others' range too. simdmix's n takes 0.06 s natively.
# hostcall's n makes wasm3 take about 0.3 s on the M4. throw's n takes
# swashm about 0.07 s on the M4 (§17), selfload's about 0.3 s.
KERNELS = [
    ("fib",      35,       20),
    ("sieve",    30,       1),
    ("matmul",   20,       2),
    ("crc32",    400,      2),
    ("sha256",   1000,     4),
    ("mandel",   1000,     50),
    ("heapsort", 20,       1),
    ("vm",       30000,    100),
    ("nbody",    3000000,  1000),
    ("memops",   2000000,  10000),
    ("simd",     4000,     4),
    ("simdmix",  100000,   4),
    ("hostcall", 20000000, 1000),
    ("tailcall", 200000,   100),
    ("throw",    1000000,  1000),
    ("selfload", 20,       1),
    ("gc_listseq",      3500,     2),
    ("gc_listseq_lin",  3500,     2),
    ("gc_listperm",     3500,     2),
    ("gc_listperm_lin", 3500,     2),
    ("gc_tree",         15000,    10),
    ("gc_tree_lin",     15000,    10),
    ("gc_aos",          25000,    10),
    ("gc_aos_lin",      25000,    10),
    ("gc_array",        3500,     2),
    ("gc_array_lin",    3500,     2),
    ("gc_alloc",        20000000, 1000),
    ("gc_alloc_lin",    20000000, 1000),
    ("gc_cast",         14000,    4),
    ("gc_cast_lin",     14000,    4),
    ("gc_refs",         60000,    100),
    ("gc_refs_lin",     60000,    100),
    ("gc_young",        2700000,  100),
    ("gc_young_lin",    2700000,  100),
]
# The GC kernels' n make their twins take 0.1-0.2 s under swashm on the
# M4 (the GC kernels could not be timed before the heap).

# Kernels that use SIMD (design §10.1's simd, a -msimd128 dot product and
# blur, and simdmix). wasm3 has no SIMD; see the header.
SIMD_KERNELS = {"simd", "simdmix"}

# Kernels that import env.hostfn: wasm3 runs them through wasm3host, and
# wabt's wasm-interp cannot check them.
HOST_KERNELS = {"hostcall"}

# Kernels built with -mtail-call (3.0 tail calls, M6): every call between
# their functions is a return_call. wasm3 (its tail-call support) runs
# them, but like hostcall they stay outside the geomeans and the target.
TAIL_KERNELS = {"tailcall"}

# Kernels that use 3.0 exception handling (M10): assembled from .wat by
# wasm-tools. Neither wasm3 nor wabt runs them.
EXN_KERNELS = {"throw"}

# swashm itself in Wasm: C++ (selfload.cpp) on the unity build, whose
# flags these are beside the C kernels' own, and the module it embeds.
SELF_KERNELS = {"selfload"}
SELF_FLAGS = ["-x", "c++", "-std=c++20", "-fno-exceptions", "-fno-rtti",
              "-fno-threadsafe-statics", "-fno-math-errno"]
SELF_MODULE = "wasi/tests/files.wasm"

# The GC kernels (M11) and their linear-memory twins, which --gc times
# against each other: the field-access ones are judged (GC_JUDGED,
# within GC_LIMIT, best of GC_REPS), the rest reported. See the header.
GC_KERNELS = {"gc_listseq", "gc_listperm", "gc_tree", "gc_aos",
              "gc_array", "gc_alloc", "gc_cast", "gc_refs", "gc_young"}
LIN_KERNELS = {k + "_lin" for k in GC_KERNELS}
GC_JUDGED = {"gc_listseq", "gc_listperm", "gc_tree", "gc_aos", "gc_array"}
GC_LIMIT = 1.30
GC_REPS = 11
# --gc --against (M12): candidate / master on the allocation kernels,
# their geomean at most GC_ALLOC_LIMIT (an improvement of at least 15%),
# and on each access kernel at most GC_ACCESS_LIMIT (at most 3% slower).
GC_ALLOC = {"gc_alloc", "gc_tree", "gc_young"}
GC_ACCESS = {"gc_listseq", "gc_listperm", "gc_aos", "gc_array", "gc_cast",
             "gc_refs"}
GC_ALLOC_LIMIT = 0.85
GC_ACCESS_LIMIT = 1.03

# The kernels outside the G-perf set, by their mark in the tables.
OUTSIDE = (("*", SIMD_KERNELS), ("+", HOST_KERNELS), ("^", TAIL_KERNELS),
           ("!", EXN_KERNELS), ("~", SELF_KERNELS), ("%", GC_KERNELS),
           ("=", LIN_KERNELS))

# Wasm 2.0 without SIMD: the MVP plus exactly 2.0's other features
# (SIMD_KERNELS add -msimd128, never -mrelaxed-simd; TAIL_KERNELS add
# -mtail-call, which wabt then checks with WABT_TAIL). No
# FP contraction, as for the natives: Wasm has no FMA, but clang folds
# llvm.fmuladd fused when unrolling makes its operands constant, which
# changed nbody's checksum.
WASM_FLAGS = [
    "--target=wasm32", "-mcpu=mvp", "-mmutable-globals", "-msign-ext",
    "-mnontrapping-fptoint", "-mbulk-memory", "-mmultivalue",
    "-mreference-types", "-O2", "-ffp-contract=off", "-nostdlib",
    "-Wl,--no-entry",
]
WABT_V2 = [
    "--disable-exceptions", "--disable-tail-call", "--disable-memory64",
    "--disable-multi-memory", "--disable-extended-const",
    "--disable-relaxed-simd",
]
WABT_TAIL = [f for f in WABT_V2 if f != "--disable-tail-call"]
TARGETS = {"M2": (1.5, 2.0), "M5": (1.0, 1.25)}

# The cost modes: the base and variant settings' names, and the §10.2
# M5 target on variant / base, as (geomean at most, every kernel at
# most), None where the target says nothing.
COSTS = {
    "fuel":  ("nofuel", "fuel", 1.03, 1.10),
    "slice": ("unlimited", "default", 1.02, None),
    "O0":    ("-O2", "-O0", None, 5.0),
    "debug": ("default", "debug", None, None),
    "master": ("master", "candidate", 1.03, None),
}

# The regression gate (design §10.3, from M10): GATE_SESSIONS sessions,
# each best of GATE_REPS at niceness 0 with its geomean within COSTS's
# limit for master, and each kernel's median over them at most
# GATE_KERNEL. A median above GATE_WATCH is a watch item. --cost master
# prints its ratios to RDIGITS decimals, the values judged.
GATE_SESSIONS = 3
GATE_REPS = 11
GATE_KERNEL = 1.10
GATE_WATCH = 1.05
RDIGITS = 4
# Kernels outside 2.0, which an older master may not load.
NOT20_KERNELS = TAIL_KERNELS | EXN_KERNELS | GC_KERNELS

# --load's ladder: bigwasm's function counts, about 1 KB to 10 MB. The
# last is big.wasm, the "big" module of §10.1.
LADDER = [1, 2, 6, 20, 60, 200, 600, 2000, 6000, 20000]
BIGFUNCS = 20000

# --host: the host's CPU load is sampled HOSTSAMPLES times, HOSTSETTLE
# seconds apart starting after staging, and the header warns when every
# sample is above HOSTBUSY percent (LoadPercentage averages all of the
# i9's 24 logical processors: one busy process reads about 4%).
HOSTSAMPLES = 3
HOSTSETTLE = 3
HOSTBUSY = 10

# --host: (host, pin, staging directory under %TMP%), else None.
REMOTE = None
SSHCTL = None


def die(msg):
    print(f"run.py: {msg}", file=sys.stderr)
    sys.exit(2)


def default_compiler(name, fallback):
    path = f"/opt/homebrew/opt/llvm/bin/{name}"
    return path if os.access(path, os.X_OK) else fallback


def check(cmd, **kw):
    """Run cmd quietly; on failure show its output and exit."""
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       **({"stdin": subprocess.DEVNULL} | kw))
    if r.returncode:
        sys.stderr.write(r.stdout.decode(errors="replace"))
        die(f"failed ({r.returncode}): {' '.join(cmd)}")
    return r.stdout.decode(errors="replace")


def read_cache(build):
    """A configured tree's CMakeCache.txt as {name: value}, or None."""
    path = os.path.join(build, "CMakeCache.txt")
    if not os.path.exists(path):
        return None
    cache = {}
    with open(path) as f:
        for line in f:
            m = re.match(r"^([A-Za-z_0-9]+):[A-Z]+=(.*)$", line.rstrip("\n"))
            if m:
                cache[m.group(1)] = m.group(2)
    return cache


def same_program(a, b):
    """Whether two compiler names, as given or as cached, are one file."""
    if a == b:
        return True
    pa, pb = shutil.which(a), shutil.which(b)
    return bool(pa and pb) and os.path.realpath(pa) == os.path.realpath(pb)


def stale_defs(cache, defs):
    """The defs a configured tree disagrees with: (compilers, others),
    each a list of (name, cached, wanted). A tree configured earlier
    keeps its compiler, which CMake cannot change in place, so a later
    --cxx or --cc with the same --build-dir would time the old one."""
    compilers, others = [], []
    for k, v in defs.items():
        old = cache.get(k)
        if k in ("CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER"):
            if old is None or not same_program(old, v):
                compilers.append((k, old, v))
        elif old != v:
            others.append((k, old, v))
    return compilers, others


def stale_source(cache, src):
    """The source directory a configured tree was made from, if not src,
    else None. CMake cannot move a tree to other sources, so a --build-dir
    reused with another --against, or from another checkout, would build
    and time the old sources under the new name."""
    old = cache.get("CMAKE_HOME_DIRECTORY")
    if old is None or os.path.realpath(old) != os.path.realpath(src):
        return str(old)
    return None


@functools.lru_cache
def compiler_version(cc):
    """A compiler's version, "23.1.8", from its macros, or None."""
    try:
        r = subprocess.run([cc, "-dM", "-E", "-x", "c", os.devnull],
                           stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                           stdin=subprocess.DEVNULL, text=True)
    except OSError:
        return None
    d = dict(re.findall(r"^#define (\w+) (\S+)$", r.stdout, re.M))
    names = (("__clang_major__", "__clang_minor__", "__clang_patchlevel__")
             if "__clang__" in d else
             ("__GNUC__", "__GNUC_MINOR__", "__GNUC_PATCHLEVEL__"))
    return ".".join(d[n] for n in names) if all(n in d for n in names) \
        else None


def stale_version(build, defs):
    """(name, version, version now) of a compiler in defs that is another
    version than when CMake recorded it in the tree, else None. An
    upgrade changes no path, and ninja doesn't rebuild for it, so a tree
    whose sources stayed, as master's do, would keep the old compiler's
    code and be timed against the new one's."""
    for var, lang in (("CMAKE_C_COMPILER", "C"),
                      ("CMAKE_CXX_COMPILER", "CXX")):
        new = compiler_version(defs[var]) if var in defs else None
        for path in glob.glob(os.path.join(glob.escape(build), "CMakeFiles",
                                           "*", f"CMake{lang}Compiler.cmake")):
            with open(path) as f:
                m = re.search(rf'^set\(CMAKE_{lang}_COMPILER_VERSION '
                              rf'"([\d.]+)"\)', f.read(), re.M)
            # Apple clang's has a fourth number there
            if new and m and not f"{m[1]}.".startswith(f"{new}."):
                return defs[var], m[1], new
    return None


def cmake_build(src, build, defs, targets):
    cache = read_cache(build)
    configured = os.path.exists(os.path.join(build, "build.ninja"))
    if configured and cache is not None:
        old = stale_source(cache, src)
        if old:
            die(f"{build} was configured from {old}, not {src}: pick "
                f"another --build-dir (one per source tree)")
        compilers, others = stale_defs(cache, defs)
        if compilers:
            k, old, v = compilers[0]
            die(f"{build} was configured with {k}={old}, not {v}: pick "
                f"another --build-dir (one per compiler)")
        stale = stale_version(build, defs)
        if stale:
            die(f"{build} was built by {stale[0]} {stale[1]}, which is "
                f"{stale[2]} now: remove it, or pick another --build-dir")
        configured = not others     # reconfigure with the new values
    if not configured:
        check(["cmake", "-G", "Ninja", "-S", src, "-B", build] +
              [f"-D{k}={v}" for k, v in defs.items()])
    check(["ninja", "-C", build] + targets)


def build_wasm3(build, cc, src):
    if not os.path.isdir(src):
        die(f"{src} not found: pass --wasm3 or --only")
    cmake_build(src, build, {
        "CMAKE_BUILD_TYPE": "Release",
        "CMAKE_C_COMPILER": cc,
        "CMAKE_C_FLAGS": "-Dd_m3GuardedMemory=0",
        "BUILD_WASI": "simple",
    }, [])
    return os.path.join(build, "wasm3")


def build_wasm3host(build, cc, src):
    """bench/wasm3host.c on the libm3.a of build_wasm3's tree."""
    exe = os.path.join(build, "wasm3host")
    lib = os.path.join(build, "source", "libm3.a")
    c = os.path.join(HERE, "wasm3host.c")
    if (not os.path.exists(exe) or
            os.path.getmtime(exe) < max(map(os.path.getmtime, [lib, c]))):
        check([cc, "-O3", "-Dd_m3GuardedMemory=0", "-I",
               os.path.join(src, "source"), "-o", exe, c, lib, "-lm"])
    return exe


def build_swashm(build, cxx, extra=None, targets=("swashm-bench",),
                 src=ROOT):
    defs = {
        "CMAKE_BUILD_TYPE": "Release",
        "CMAKE_CXX_COMPILER": cxx,
        "SWASHM_BENCH": "ON",
        "SWASHM_TESTS": "OFF",
        "SWASHM_TOOLS": "OFF",
    }
    defs.update(extra or {})
    cmake_build(src, build, defs, list(targets))
    return os.path.join(build, "bench", "swashm-bench")


def is_simd(kernel):
    return kernel in SIMD_KERNELS


def no_wasm3(kernel):
    """wasm3 cannot run it: SIMD, exception handling or GC."""
    return (kernel in SIMD_KERNELS or kernel in EXN_KERNELS or
            kernel in GC_KERNELS)


def native_of(kernel):
    """The kernel whose .c is its native reference: a twin's GC kernel."""
    return kernel[:-4] if kernel in LIN_KERNELS else kernel


def source_of(kernel):
    """The kernel's C or C++ source, in KDIR."""
    return native_of(kernel) + (".cpp" if kernel in SELF_KERNELS else ".c")


def by_default(kernel):
    """Timed when no kernel is named: all but the GC kernels and their
    twins, which --gc times (see the header)."""
    return kernel not in GC_KERNELS and kernel not in LIN_KERNELS


def in_gset(kernel):
    """In the G-perf set: the geomeans and the targets."""
    return not any(kernel in ks for _, ks in OUTSIDE)


def gperf():
    """The G-perf set: the ten kernels the geomeans cover."""
    return [k for k, _, _ in KERNELS if in_gset(k)]


def unrun(names):
    """How a verdict on "every kernel" tells of those that a run without
    names times and this one didn't, or "" if there are none."""
    n = sum(by_default(k) and k not in names for k, _, _ in KERNELS)
    return f"; {n} not run" if n else ""


def judge(target, rs, judged, failed, gmax, kmax, digits, left=""):
    """The verdict line on a target. rs maps kernels to their ratios;
    judged lists the kernels run that the target covers; failed, every
    kernel run that failed in either arm or engine, whether or not the
    target covers it. The geomean test needs the whole G-perf set: on
    fewer kernels it is left out, and the line says so. Any failure is
    a FAIL, since "every kernel" was not measured. left is unrun's."""
    gset = gperf()
    full = all(k in judged for k in gset)
    tests = []
    if gmax is not None and full:
        tests.append(f"geomean <= {gmax:.2f}x")
    if kmax is not None:
        tests.append(f"every kernel <= {kmax:.2f}x")
    head = f"# {target} target, {' and '.join(tests)}"
    partial = left
    if gmax is not None and not full:
        n = sum(k in judged for k in gset)
        partial += (f";\n#   {n} of the {len(gset)} G-perf kernels ran, so "
                    f"the geomean <= {gmax:.2f}x test is not judged")
    if not tests:
        return f"# {target} target: no verdict{partial}"
    if failed:
        return f"{head}: FAIL ({', '.join(failed)} failed{partial})"
    if not judged:
        return None
    worst = max(judged, key=lambda k: rs[k])
    ok = rs[worst] <= kmax if kmax is not None else True
    gtext = ""
    if gmax is not None and full:
        g = geomean([rs[k] for k in gset])
        ok &= g <= gmax
        gtext = f"geomean {g:.{digits}f}x, "
    return (f"{head}: {'PASS' if ok else 'FAIL'} ({gtext}worst {worst} "
            f"{rs[worst]:.{digits}f}x{partial})")


def label(kernel):
    return kernel + "".join(m for m, ks in OUTSIDE if kernel in ks)


def cost_footer(gset):
    """The note under a cost table on its geomean, gset the G-perf
    kernels run, and on the marked kernels outside it."""
    ms = [m for m, _ in OUTSIDE]
    marks = ", ".join(ms[:-1]) + " and " + ms[-1]
    if gset and len(gset) < len(gperf()):
        return (f"# the geomean covers the {len(gset)} G-perf kernels "
                f"named, not all {len(gperf())}; {marks}\n#   kernels "
                f"are outside it, but count for \"every kernel\"")
    return (f"# the geomean is over the G-perf set; {marks} kernels are "
            f"outside it, but\n#   count for \"every kernel\"")


def build_native(build, cc, kernel):
    os.makedirs(build, exist_ok=True)
    src = os.path.join(KDIR, source_of(kernel))
    exe = os.path.join(build, native_of(kernel))
    deps = [src, os.path.join(KDIR, "common.h"),
            os.path.join(KDIR, "native.c")]
    flags = []
    if kernel in SELF_KERNELS:
        flags = SELF_FLAGS
        deps += [os.path.join(ROOT, f) for f in ("swashm.h", SELF_MODULE)]
        deps += glob.glob(os.path.join(glob.escape(ROOT), "src", "*"))
    # Beside it, the compiler that built it: another one, or another
    # version, builds it again
    stamp = f"{exe}.cc"
    ident = f"{shutil.which(cc)} {compiler_version(cc)}\n"
    was = ""
    if os.path.exists(stamp):
        with open(stamp) as f:
            was = f.read()
    if (not os.path.exists(exe) or was != ident or
            os.path.getmtime(exe) < max(map(os.path.getmtime, deps))):
        check([cc, "-O2", "-ffp-contract=off", *flags,
               f'-DKERNEL="{src}"', "-o", exe,
               os.path.join(KDIR, "native.c")])
        with open(stamp, "w") as f:
            f.write(ident)
    return exe


def sshctl():
    """--host's ssh ControlPath: %C, a fixed-length hash of the
    connection, in a new private directory under /tmp, never under
    --build-dir. A socket path is limited to 104 bytes on macOS, and ssh
    first listens on ControlPath plus 17 bytes, so a deep --build-dir
    failed every --host mode. Removed at exit, its master closed."""
    import atexit
    import tempfile
    d = tempfile.mkdtemp(prefix="swb", dir="/tmp" if os.path.isdir("/tmp")
                         else None)
    path = os.path.join(d, "%C")

    def done():
        if REMOTE:
            subprocess.run(ssh(REMOTE[0]) + ["-O", "exit"],
                           stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL,
                           stdin=subprocess.DEVNULL)
        shutil.rmtree(d, ignore_errors=True)
    atexit.register(done)
    return path


def ssh(host):
    return ["ssh", "-o", "BatchMode=yes", "-o", "ControlMaster=auto",
            "-o", "ControlPersist=300", "-o", f"ControlPath={SSHCTL}", host]


def run_remote(cmd):
    """Run cmd in the staging directory on REMOTE's host, pinned by
    wintime; return (wall seconds, status, output)."""
    host, pin, rdir = REMOTE
    line = (f"cd /d %TMP%\\{rdir} && wintime.exe {pin} " + " ".join(cmd))
    r = subprocess.run(ssh(host) + [line], stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
    out = r.stdout.decode(errors="replace")
    m = re.search(r"^wintime: ([\d.]+) ([\d.]+) (\d+)\s*$", out, re.M)
    if r.returncode or not m:
        return 0.0, r.returncode or 255, out
    return float(m.group(1)), int(m.group(3)), out


def run_cpu(cmd):
    """Run cmd; return (CPU seconds of the child, status, output). With
    --host, the wall seconds of the pinned process instead."""
    if REMOTE:
        return run_remote(cmd)
    import resource     # POSIX only: --self-test runs on Windows too
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       stdin=subprocess.DEVNULL)
    after = resource.getrusage(resource.RUSAGE_CHILDREN)
    cpu = ((after.ru_utime - before.ru_utime) +
           (after.ru_stime - before.ru_stime))
    return cpu, r.returncode, r.stdout.decode(errors="replace")


SWASHM_SUM = re.compile(r"^checksum: (\d+)\r?$", re.M)
CHECKSUM = {
    "swashm":  SWASHM_SUM,
    "native":  SWASHM_SUM,
    "base":    SWASHM_SUM,
    "variant": SWASHM_SUM,
    "master":  SWASHM_SUM,          # --gc --against's third arm
    "wasm3":   re.compile(r"^Result: (-?\d+)\r?$", re.M),
}


def one_run(engine, cmd):
    """CPU time of one run, or None, and the checksum mod 2^32 or an
    error message."""
    cpu, status, out = run_cpu(cmd)
    m = CHECKSUM[engine].search(out)
    if status or not m:
        last = out.strip().splitlines()[-1:] or [f"exit {status}"]
        return None, f"exit {status}: {last[0]}"
    return cpu, int(m.group(1)) % 2**32


def measure(cmds, k, n, want, reps, errors):
    """Each engine's best CPU time on a kernel, or None after a failure
    or a wrong checksum (but the native selfload is src/ as it is, not
    the snapshot: see the header). The engines take turns, rep by rep, so
    that a change in the machine's load hits them alike."""
    best = {e: None for e in cmds}
    failed = set()
    for _ in range(reps):
        for e in cmds:
            if e in failed:
                continue
            t, c = one_run(e, cmds[e](k, n))
            if t is None:
                errors.append(f"{k}: {e}: {c}")
            elif c != want and not (e == "native" and k in SELF_KERNELS):
                errors.append(f"{k}: {e}: checksum {c}, expected {want}")
            else:
                best[e] = t if best[e] is None else min(best[e], t)
                continue
            failed.add(e)
            best[e] = None
    return best


def read_kernels():
    path = os.path.join(KDIR, "kernels.txt")
    r = {}
    if not os.path.exists(path):
        return r
    with open(path) as f:
        for line in f:
            if line[:1].isalpha():
                k, n, c, sn, sc = line.split()
                r[k] = (int(n), int(c), int(sn), int(sc))
    return r


def build_kernels(args, names):
    """Rebuild the named kernels (all when none are named), keeping the
    others' lines of kernels.txt."""
    wasm_cc = args.wasm_cc or default_compiler("clang", "wasm32-clang")
    validate = shutil.which("wasm-validate")
    interp = shutil.which("wasm-interp")
    old = read_kernels()
    lines = []
    for k, n, sn in KERNELS:
        if names and k not in names:
            if k in old:
                on, oc, osn, osc = old[k]
                lines.append(f"{k:<9} {on:<8} {oc:<11} {osn:<6} {osc}\n")
            continue
        src = os.path.join(KDIR, source_of(k))
        out = os.path.join(KDIR, f"{k}.wasm")
        simd = ["-msimd128"] if is_simd(k) else []
        # Without its names, 35 KB
        own = SELF_FLAGS + ["-Wl,--strip-all"] if k in SELF_KERNELS else []
        tail = k in TAIL_KERNELS
        exn = k in EXN_KERNELS
        gc = k in GC_KERNELS
        wabt = WABT_TAIL if tail else WABT_V2
        if gc or k in LIN_KERNELS:
            # Hand-written: a GC kernel must be 2.0 plus GC, and use it,
            # a twin 2.0 (wabt checks it below too).
            tools = shutil.which("wasm-tools")
            if not tools:
                die(f"{k}: wasm-tools assembles {k}.wat: not found")
            check([tools, "parse", "-o", out,
                   os.path.join(KDIR, f"{k}.wat")])
            check([tools, "validate", "-f",
                   "wasm2,gc,function-references" if gc else "wasm2", out])
            r = subprocess.run([tools, "validate", "-f", "wasm2", out],
                               stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)
            if gc and not r.returncode:
                die(f"{k}: no GC in {out}")
        elif exn:
            # Hand-written: wasm-tools assembles it and checks that it
            # is 2.0 plus exceptions, and uses them.
            tools = shutil.which("wasm-tools")
            if not tools:
                die(f"{k}: wasm-tools assembles {k}.wat: not found")
            check([tools, "parse", "-o", out,
                   os.path.join(KDIR, f"{k}.wat")])
            check([tools, "validate", "-f", "wasm2,exceptions", out])
            r = subprocess.run([tools, "validate", "-f", "wasm2", out],
                               stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)
            if not r.returncode:
                die(f"{k}: no exception handling in {out}")
        else:
            check([wasm_cc] + WASM_FLAGS + simd + own +
                  (["-mtail-call"] if tail else []) + ["-o", out, src])
        if exn or gc:
            pass        # wabt cannot read it: wasm-tools checked it
        elif validate and tail:
            # 2.0 with tail calls, and it must use them.
            check([validate] + WABT_TAIL + ["--disable-simd", out])
            r = subprocess.run([validate] + WABT_V2 + ["--disable-simd", out],
                               stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)
            if not r.returncode:
                die(f"{k}: no tail calls in {out}")
        elif validate and not simd:
            check([validate] + WABT_V2 + ["--disable-simd", out])
        elif validate:
            # 2.0 with SIMD, and it must use SIMD: the compiler did
            # vectorize it.
            check([validate] + WABT_V2 + [out])
            r = subprocess.run([validate] + WABT_V2 + ["--disable-simd", out],
                               stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)
            if not r.returncode:
                die(f"{k}: no SIMD instructions in {out}")
        exe = build_native(os.path.join(args.build_dir, "native"),
                           args.cc, k)
        sums = []
        for nn in (n, sn):
            _, c = one_run("native", [exe, str(nn)])
            if not isinstance(c, int):
                die(f"{k}: native: {c}")
            sums.append(c)
        engine = shutil.which("wasmtime")
        if gc and engine:
            r = subprocess.run([engine, "run", "-W",
                                "gc=y,function-references=y", "--invoke",
                                "run", out, str(sn)],
                               stdout=subprocess.PIPE,
                               stderr=subprocess.DEVNULL, text=True)
            got = r.stdout.split()[-1:]
            if (r.returncode or not got or
                    int(got[0]) % 2**32 != sums[1]):
                die(f"{k}: wasmtime: {r.stdout.strip()}, native "
                    f"{sums[1]}")
        if interp and k not in HOST_KERNELS and not exn and not gc:
            r = subprocess.run([interp] + wabt +
                               [out, "-r", "run", "-a", f"i32:{sn}"],
                               stdout=subprocess.PIPE, text=True)
            want = f"=> i32:{sums[1]}"
            if want not in r.stdout:
                die(f"{k}: wasm-interp: {r.stdout.strip()}, native {want}")
        size = os.path.getsize(out)
        print(f"{k:<9} {size:5} bytes  n {n:<8} {sums[0]:<11} "
              f"smoke {sn:<6} {sums[1]}")
        lines.append(f"{k:<9} {n:<8} {sums[0]:<11} {sn:<6} {sums[1]}\n")
    ver = subprocess.run([wasm_cc, "--version"], stdout=subprocess.PIPE,
                         text=True).stdout.splitlines()[0]
    with open(os.path.join(KDIR, "kernels.txt"), "w") as f:
        f.write("# bench/kernels/kernels.txt: written by bench/run.py "
                "--build-kernels\n")
        f.write(f"# .wasm built by: {ver}\n")
        f.write("# Native checksums (unsigned) at the benchmark n and "
                "at the smoke n,\n# from native.c with -O2 "
                "-ffp-contract=off.\n")
        f.write("# kernel  n        checksum    smoke  checksum\n")
        f.writelines(lines)


def geomean(xs):
    return math.exp(sum(map(math.log, xs)) / len(xs)) if xs else None


def fmt(t):
    return "-" if t is None else f"{t:.3f}"


def ratio(a, b):
    return a / b if a and b else None


def rfmt(r):
    return "-" if r is None else f"{r:.2f}x"


def host_busy(pcts):
    """Why a remote host's load samples (LoadPercentage strings, "?"
    where ssh read none) do not show it idle, or None: no sample read,
    or every one read above HOSTBUSY percent (one quiet sample shows a
    passing burst)."""
    read = [int(p) for p in pcts if p.isdigit()]
    if not read:
        return "did not report its load"
    if min(read) > HOSTBUSY:
        return f"is busy, its load above {HOSTBUSY}% in every sample"
    return None


def header(args):
    load = os.getloadavg()
    timing = "wall times of the pinned process" if REMOTE else "CPU times"
    loads = ("" if args.load else
             f"; {args.loads} swashm load{'s' if args.loads > 1 else ''} "
             f"per run" if args.loads else "; swashm loads for 20 ms per run")
    print(f"# best of {args.reps} {timing} (s); load average "
          f"{load[0]:.2f} {load[1]:.2f} {load[2]:.2f}; niceness "
          f"{os.nice(0)}{loads}")
    if REMOTE:
        host, pin, _ = REMOTE
        # Staging (scp, then g++) has just finished: let it settle, then
        # sample the host's load a few times.
        pcts = []
        for i in range(HOSTSAMPLES):
            time.sleep(HOSTSETTLE)
            r = subprocess.run(ssh(host) + [
                "powershell -NoProfile -Command \"(Get-CimInstance "
                "Win32_Processor).LoadPercentage\""],
                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            pcts.append(r.stdout.strip() or "?")
        print(f"# host {host}, pinned to logical processor {pin}; its CPU "
              f"load {'%, '.join(pcts)}% ({HOSTSETTLE} s apart, after "
              f"staging)")
        busy = host_busy(pcts)
        if busy:
            print(f"# warning: {host} {busy}; other processes may compete "
                  f"for the CPU")
        check_core()
    elif load[0] > 1.5:
        print("# warning: the machine is busy; other processes compete "
              "for the CPU")


def compare(args, cmds, names, table):
    """The engines' comparison: the table, geomeans and verdict."""
    header(args)
    if args.markdown:
        print("| kernel | n | native | wasm3 | swashm | swashm / wasm3 | "
              "swashm / native |")
        print("|---|---:|---:|---:|---:|---:|---:|")
    else:
        print(f"{'kernel':<9} {'n':>8} {'native':>7} {'wasm3':>7} "
              f"{'swashm':>7} {'sw/w3':>7} {'sw/nat':>7}  checksum")

    ok = True
    gset = [k for k in names if in_gset(k)]
    failed = []
    times = {e: [] for e in ("native", "wasm3", "swashm")}
    ratios = []
    rs3 = {}
    natratios = []
    errors = []
    for k in names:
        n, want = table[k][0], table[k][1]
        kcmds = {e: c for e, c in cmds.items()
                 if not (e == "wasm3" and no_wasm3(k))}
        best = measure(kcmds, k, n, want, args.reps, errors)
        row = {}
        cell = {}
        for e in ("native", "wasm3", "swashm"):
            row[e] = best.get(e)
            cell[e] = fmt(row[e])
            if e == "wasm3" and no_wasm3(k):
                cell[e] = "n/a"
            elif row[e] is not None:
                if in_gset(k):
                    times[e].append(row[e])
            elif e in kcmds:
                ok = False
                if k not in failed:
                    failed.append(k)
        r3 = ratio(row["swashm"], row["wasm3"])
        rn = ratio(row["swashm"], row["native"])
        if in_gset(k):
            if r3 is not None:
                ratios.append(r3)
                rs3[k] = r3
            if rn is not None:
                natratios.append(rn)
        rs = "n/a" if no_wasm3(k) else rfmt(r3)
        if args.markdown:
            print(f"| {label(k)} | {n} | {cell['native']} | "
                  f"{cell['wasm3']} | {cell['swashm']} | {rs} | "
                  f"{rfmt(rn)} |")
        else:
            print(f"{label(k):<9} {n:>8} {cell['native']:>7} "
                  f"{cell['wasm3']:>7} {cell['swashm']:>7} {rs:>7} "
                  f"{rfmt(rn):>7}  {want}", flush=True)

    # Geomeans over the G-perf set alone, and only when it is complete.
    full = len(gset)
    g = {e: geomean(ts) if full and len(ts) == full else None
         for e, ts in times.items()}
    gr = geomean(ratios) if full and len(ratios) == full else None
    gn = geomean(natratios) if full and len(natratios) == full else None
    if args.markdown:
        print(f"| geomean | | {fmt(g['native'])} | {fmt(g['wasm3'])} | "
              f"{fmt(g['swashm'])} | {rfmt(gr)} | {rfmt(gn)} |")
    else:
        print(f"{'geomean':<9} {'':>8} {fmt(g['native']):>7} "
              f"{fmt(g['wasm3']):>7} {fmt(g['swashm']):>7} {rfmt(gr):>7} "
              f"{rfmt(gn):>7}")

    if gset and len(gset) < len(gperf()):
        print(f"# the geomeans cover the {len(gset)} G-perf kernels named, "
              f"not all {len(gperf())}")
    if any(is_simd(k) for k in names):
        print("# * SIMD kernel: wasm3 has no SIMD, so swashm against "
              "native only; not in the\n#   geomeans or the target, "
              "which cover the kernels wasm3 runs")
    if any(k in HOST_KERNELS for k in names):
        print("# + host-call kernel, on wasm3 through bench/wasm3host.c; "
              "not in the geomeans\n#   or the target, which stay over "
              "the ten G-perf kernels")
    if any(k in TAIL_KERNELS for k in names):
        print("# ^ tail-call kernel (3.0, M6): not in the geomeans or the "
              "target, which stay\n#   over the ten G-perf kernels")
    if any(k in EXN_KERNELS for k in names):
        print("# ! exception kernel (3.0, M10): wasm3 has no exception "
              "handling, so swashm\n#   against native only; not in the "
              "geomeans or the target")
    if any(k in SELF_KERNELS for k in names):
        print("# ~ swashm in Wasm loading a module, a snapshot of src/, "
              "which native is as it\n#   is now: not in the geomeans or "
              "the target")
    if any(k in GC_KERNELS for k in names):
        print("# % GC kernel (3.0, M11): wasm3 has no GC, so swashm against "
              "native only; not\n#   in the geomeans or the target (--gc "
              "judges it against its twin)")
    if any(k in LIN_KERNELS for k in names):
        print("# = a GC kernel's linear-memory twin (M11): not in the "
              "geomeans or the target")
    for err in errors:
        print(f"run.py: {err}", file=sys.stderr)
    if REMOTE:
        check_core()
    if "swashm" in cmds and "wasm3" in cmds:
        # The target covers the G-perf kernels; a failure anywhere,
        # simd and hostcall included, fails it.
        gmax, kmax = TARGETS[args.target]
        line = judge(args.target, rs3, gset, failed, gmax, kmax, 2)
        if line:
            print(line)
    return 0 if ok else 1


def gc_verdict(rs, judged, failed):
    """--gc's verdict line: each judged kernel run (GC_JUDGED) within
    GC_LIMIT of its twin; rs maps GC kernels to kernel / twin ratios,
    failed lists the GC kernels whose kernel or twin failed. Any failure
    is a FAIL; with no judged kernel run, no verdict."""
    head = (f"# GC target (M11, M12), field-access kernels <= "
            f"{GC_LIMIT:.2f}x their twins")
    if failed:
        return f"{head}: FAIL ({', '.join(failed)} failed)"
    if not judged:
        return f"{head}: no verdict (no field-access kernel ran)"
    worst = max(judged, key=lambda k: rs[k])
    ok = rs[worst] <= GC_LIMIT
    left = sorted(GC_JUDGED - set(judged))
    part = f"; {len(left)} not run" if left else ""
    return (f"{head}: {'PASS' if ok else 'FAIL'} (worst {worst} "
            f"{rs[worst]:.2f}x{part})")


def gc_alloc_verdict(rm, failed):
    """--gc --against's allocation verdict (M12): the geomean of
    candidate / master over GC_ALLOC at most GC_ALLOC_LIMIT; rm maps GC
    kernels to candidate / master ratios, failed lists the GC kernels
    that failed in any arm. Judged only when all of GC_ALLOC ran."""
    head = (f"# M12 GC target, allocation kernels' geomean <= "
            f"{GC_ALLOC_LIMIT:.2f}x master")
    bad = sorted(set(failed) & GC_ALLOC)
    if bad:
        return f"{head}: FAIL ({', '.join(bad)} failed)"
    left = sorted(GC_ALLOC - set(rm))
    if left:
        return f"{head}: no verdict ({', '.join(left)} not run)"
    g = geomean([rm[k] for k in sorted(GC_ALLOC)])
    ok = g <= GC_ALLOC_LIMIT
    return f"{head}: {'PASS' if ok else 'FAIL'} (geomean {g:.3f}x)"


def gc_access_verdict(rm, failed):
    """--gc --against's access verdict (M12): each of GC_ACCESS that ran
    at most GC_ACCESS_LIMIT of master; any failure among them is a
    FAIL. With none run, no verdict."""
    head = (f"# M12 GC target, access kernels each <= "
            f"{GC_ACCESS_LIMIT:.2f}x master")
    bad = sorted(set(failed) & GC_ACCESS)
    if bad:
        return f"{head}: FAIL ({', '.join(bad)} failed)"
    ran = sorted(GC_ACCESS & set(rm))
    if not ran:
        return f"{head}: no verdict (no access kernel ran)"
    worst = max(ran, key=lambda k: rm[k])
    ok = rm[worst] <= GC_ACCESS_LIMIT
    left = sorted(GC_ACCESS - set(ran))
    part = f"; {len(left)} not run" if left else ""
    return (f"{head}: {'PASS' if ok else 'FAIL'} (worst {worst} "
            f"{rm[worst]:.3f}x{part})")


def gccompare(args, names, table):
    """--gc: each GC kernel against its twin on swashm, and with
    --against against master's build too (see the header)."""
    against = bool(args.against)
    if against:
        ids = (tree_id(ROOT), tree_id(args.against))
    if REMOTE:
        stage_remote(args, ("", "master") if against else ("",),
                     wasm3=False)
        exe = "swashm-bench.exe"
        mexe = "swashm-bench-master.exe"
        kpath = lambda k: f"bench/kernels/{k}.wasm"
    else:
        exe = args.swashm or build_swashm(
            os.path.join(args.build_dir, "swashm"), args.cxx)
        mexe = against and build_swashm(
            os.path.join(args.build_dir, "swashm-master"), args.cxx,
            src=args.against)
        kpath = lambda k: os.path.join(KDIR, f"{k}.wasm")
    extra = loadargs(args) + args.swashm_args.split()
    young = ["--gcyoung", str(args.gcyoung)] if args.gcyoung else []
    cmd = lambda k, n: [exe] + extra + young + [kpath(k), str(n)]
    header(args)
    print(f"# --gc: each GC kernel against its linear-memory twin on "
          f"swashm{' and against master' if against else ''}, "
          f"alternating")
    if against:
        print(f"# candidate: {ROOT} @ {ids[0]}")
        print(f"# master: {args.against} @ {ids[1]}")
    if args.gcyoung:
        print(f"# the candidate's gcyoung: {args.gcyoung}")
    mcols = f" {'master':>7} {'/master':>7}" if against else ""
    print(f"{'kernel':<12} {'n':>8} {'gc':>7} {'twin':>7} {'ratio':>7}"
          f"{mcols}")
    rs, rm, failed, errors = {}, {}, [], []
    # The kernel as "variant", its twin as "base", master's build as
    # "master": measure alternates
    cmds = {"variant": cmd, "base": lambda k, n: cmd(k + "_lin", n)}
    if against:
        cmds["master"] = lambda k, n: [mexe] + extra + [kpath(k), str(n)]
    for k in names:
        n, want = table[k][0], table[k][1]
        best = measure(cmds, k, n, want, args.reps, errors)
        g, t = best["variant"], best["base"]
        r = ratio(g, t)
        if r is None:
            failed.append(k)
        else:
            rs[k] = r
        cells = ""
        if against:
            m = best["master"]
            q = ratio(g, m)
            if q is None:
                if k not in failed:
                    failed.append(k)
            else:
                rm[k] = q
            cells = f" {fmt(m):>7} {rfmt(q):>7}"
        note = "" if k in GC_JUDGED else "  (reported)"
        print(f"{k:<12} {n:>8} {fmt(g):>7} {fmt(t):>7} {rfmt(r):>7}"
              f"{cells}{note}", flush=True)
    for err in errors:
        print(f"run.py: {err}", file=sys.stderr)
    if REMOTE:
        check_core()
    if args.reps < GC_REPS:
        print(f"# design §11.8 judges best of {GC_REPS} (--reps "
              f"{GC_REPS}); this is best of {args.reps}")
    judged = [k for k in names if k in GC_JUDGED and k in rs]
    print(gc_verdict(rs, judged, failed))
    if against:
        print(gc_alloc_verdict(rm, failed))
        print(gc_access_verdict(rm, failed))
    return 1 if failed else 0


def cost_builds(args, bd):
    """A local cost mode's two swashm-bench builds, base and variant."""
    default = build_swashm(os.path.join(bd, "swashm"), args.cxx)
    if args.cost == "fuel":
        base = build_swashm(os.path.join(bd, "swashm-nofuel"), args.cxx,
                            {"CMAKE_CXX_FLAGS": "-DSWASHM_BENCH_NOFUEL"})
        variant = default
    elif args.cost in ("slice", "debug"):
        base = variant = default
    elif args.cost == "master":
        base = build_swashm(os.path.join(bd, "swashm-master"), args.cxx,
                            src=args.against)
        variant = default
    else:
        # A build type of its own: neither Release's -O2 nor Debug's -Og
        # and UBSan (CMakeLists.txt's swashm_flags).
        base = default
        variant = build_swashm(os.path.join(bd, "swashm-O0"), args.cxx,
                               {"CMAKE_BUILD_TYPE": "O0",
                                "CMAKE_CXX_FLAGS": "-O0"})
    return base, variant


TREEFILES = ("swashm.h", "CMakeLists.txt", "bench/swashm-bench.cpp")


def tree_id(tree):
    """What --cost master built from a tree, for --sessions to tell
    builds apart: "COMMIT[+dirty], sources HASH", HASH a SHA-256 prefix
    over src/ (as stage_remote copies it: no dot files or objects) and
    TREEFILES, paths included. The commit, from git when it can say, is
    for people; the hash is what the gate compares, so a checkout moved to
    another commit, or edited, between sessions is another build."""
    rels = []
    for d, dirs, files in os.walk(os.path.join(tree, "src")):
        dirs[:] = sorted(x for x in dirs if not x.startswith("."))
        for f in files:
            if not f.startswith(".") and not f.endswith(".o"):
                rels.append(os.path.relpath(os.path.join(d, f), tree))
    rels = sorted(r.replace(os.sep, "/") for r in rels)
    rels += [f for f in TREEFILES if os.path.exists(os.path.join(tree, f))]
    h = hashlib.sha256()
    for rel in rels:
        with open(os.path.join(tree, rel), "rb") as f:
            data = f.read()
        h.update(f"{rel}\0{len(data)}\0".encode())
        h.update(data)
    commit = "?"
    try:
        r = subprocess.run(["git", "-C", tree, "rev-parse", "--short=12",
                            "HEAD"], stdout=subprocess.PIPE,
                           stderr=subprocess.DEVNULL, text=True)
        if r.returncode == 0 and r.stdout.strip():
            commit = r.stdout.strip()
            r = subprocess.run(["git", "-C", tree, "status", "--porcelain",
                                "--untracked-files=no", "--", "src",
                                *TREEFILES], stdout=subprocess.PIPE,
                               stderr=subprocess.DEVNULL, text=True)
            if r.returncode != 0 or r.stdout.strip():
                commit += "+dirty"
    except OSError:
        pass
    return f"{commit}, sources {h.hexdigest()[:16]}"


# swashm-bench --skip-internal's status on a MALFORMED load: CTest's skip.
SKIPPED = 77


# swashm-bench's line for a load refused as an implementation limit:
# how a build with M11's contract and no heap refuses a GC kernel.
LIMITLOAD = "swashm-bench: load: implementation limit"


def unloadable(run, k, n):
    """Whether run(k, n), with --skip-internal, finds the kernel newer
    than the build: SKIPPED (a MALFORMED load) or a LIMIT load."""
    _, status, out = run_cpu(run(k, n))
    return status == SKIPPED or (status != 0 and LIMITLOAD in out)


def predates(run, names, table):
    """--cost master's kernels outside 2.0 that master's build cannot
    load: run(k, n) is its command with --skip-internal, which exits
    SKIPPED on a MALFORMED load, here at the smoke n; a GC kernel's
    LIMIT load counts too (unloadable). Such a kernel is newer than
    master's features (throw until M10 is on master, the GC kernels
    until M11 is): it has no ratio, and is left out, said so, rather
    than failed. 2.0 kernels are not asked: on one of those, a master
    that fails is a failure."""
    return [k for k in names if k in NOT20_KERNELS
            and unloadable(run, k, table[k][2])]


def cost(args, names, table):
    """A cost mode: variant against base, per kernel."""
    bname, vname, gmax, kmax = COSTS[args.cost]
    bd = args.build_dir
    bargs, vargs = [], []
    if args.cost == "slice":
        bargs = ["--slice", str(2**62)]
    if args.cost == "debug":
        vargs = ["--debug"]
    if args.cost == "master":
        # Before building: the sources the two builds are made from.
        ids = (tree_id(ROOT), tree_id(args.against))
    if REMOTE:
        # The same arms, built on the host with g++, pinned by wintime.
        v = {"fuel": "nofuel", "slice": "", "O0": "O0",
             "master": "master", "debug": ""}[args.cost]
        stage_remote(args, sorted({"", v}), wasm3=False)
        exes = {b: f"swashm-bench{'-' + b if b else ''}.exe"
                for b in ("", v)}
        if args.cost in ("fuel", "master"):
            base, variant = exes[v], exes[""]
        else:
            base, variant = exes[""], exes[v]
        kpath = lambda k: f"bench/kernels/{k}.wasm"
        compiler = f"g++ on {REMOTE[0]}"
    else:
        base, variant = cost_builds(args, bd)
        kpath = lambda k: os.path.join(KDIR, f"{k}.wasm")
        compiler = os.path.basename(args.cxx)
    extra = loadargs(args) + args.swashm_args.split()

    def cmd(exe, a):
        return lambda k, n: [exe] + a + extra + [kpath(k), str(n)]
    cmds = {"base": cmd(base, bargs), "variant": cmd(variant, vargs)}
    absent = []
    if args.cost == "master":
        absent = predates(cmd(base, ["--skip-internal"] + bargs), names,
                          table)

    header(args)
    print(f"# --cost {args.cost}: {vname} against {bname}, swashm built by "
          f"{compiler}; the two alternate run by run")
    if args.cost == "master":
        print(f"# candidate: {ROOT} @ {ids[0]}")
        print(f"# master: {args.against} @ {ids[1]}")
        if ids[0].split()[-1] == ids[1].split()[-1]:
            print("# warning: candidate and master have the same sources, so "
                  "this measures noise")
        # What tells sessions apart for --sessions: a copied file is
        # not a second session.
        print(f"# session: {time.strftime('%Y-%m-%dT%H:%M:%S')} pid "
              f"{os.getpid()}")
    if args.markdown:
        print(f"| kernel | n | {bname} | {vname} | {vname} / {bname} |")
        print("|---|---:|---:|---:|---:|")
    else:
        print(f"{'kernel':<9} {'n':>8} {bname:>9} {vname:>9} {'ratio':>8}")
    ok = True
    errors = []
    rs = {}
    # --cost master prints and judges its ratios at RDIGITS, so that
    # --sessions, reading them back, sees the values judged.
    digits = RDIGITS if args.cost == "master" else 3
    for k in names:
        n, want = table[k][0], table[k][1]
        if k in absent:
            # No ratio, so COSTROW leaves the row out of --sessions.
            cells = (label(k), n, "n/a", "n/a", "n/a")
            if args.markdown:
                print("| " + " | ".join(map(str, cells)) + " |")
            else:
                print(f"{cells[0]:<9} {cells[1]:>8} {cells[2]:>9} "
                      f"{cells[3]:>9} {cells[4]:>8}", flush=True)
            continue
        best = measure(cmds, k, n, want, args.reps, errors)
        r = ratio(best["variant"], best["base"])
        if r is None:
            ok = False
        else:
            r = round(r, digits) if args.cost == "master" else r
            rs[k] = r
        cells = (label(k), n, fmt(best["base"]), fmt(best["variant"]),
                 f"{r:.{digits}f}x" if r else "-")
        if args.markdown:
            print("| " + " | ".join(map(str, cells)) + " |")
        else:
            print(f"{cells[0]:<9} {cells[1]:>8} {cells[2]:>9} "
                  f"{cells[3]:>9} {cells[4]:>8}", flush=True)
    gset = [k for k in names if in_gset(k)]
    g = (geomean([rs[k] for k in gset])
         if gset and all(k in rs for k in gset) else None)
    gs = f"{g:.3f}x" if g else "-"
    if args.markdown:
        print(f"| geomean | | | | {gs} |")
    else:
        print(f"{'geomean':<9} {'':>8} {'':>9} {'':>9} {gs:>8}")
    print(cost_footer(gset))
    for k in absent:
        print(f"# {k}: master's build cannot load it (a feature newer "
              f"than master), so it\n#   is not timed or judged")
    if args.cost == "fuel" and args.reps < 61 and not REMOTE:
        print(f"# below best of 61, per-kernel ratios on the M4 swing by "
              f"about as much as the\n#   10% margin: §10.1 judges the "
              f"fuel cost per kernel with --reps 61")
    for err in errors:
        print(f"run.py: {err}", file=sys.stderr)
    if REMOTE:
        check_core()
    names = [k for k in names if k not in absent]
    failed = [k for k in names if k not in rs]
    if args.cost == "master":
        if args.reps != GATE_REPS or os.nice(0) != 0:
            print(f"# design §10.3 judges best of {GATE_REPS} at niceness 0 "
                  f"(--reps {GATE_REPS}); this is\n#   best of {args.reps} at "
                  f"niceness {os.nice(0)}")
        print(judge("§10.3 session", rs, names, failed, gmax, kmax, digits,
                    unrun(names)))
        print(f"# each kernel is judged by its median over {GATE_SESSIONS} "
              f"such sessions: --sessions")
        return 0 if ok else 1
    line = judge("M5", rs, names, failed, gmax, kmax, 3, unrun(names))
    if line:
        print(line)
    return 0 if ok else 1


COSTROW = re.compile(r"^([a-z0-9_]+)[*+^!~%=]? +\d+ +\S+ +\S+ +"
                     r"(?:([\d.]+)x|-)$")
BESTLINE = re.compile(r"^# best of (\d+) .*; niceness (-?\d+)")
COSTLINE = re.compile(r"^# --cost master: .*, swashm built by (.+?); the two")
# "# candidate: PATH @ ID" and "# master: PATH @ ID", ID from tree_id;
# outputs before tree_id name master by PATH alone.
TREELINE = re.compile(r"^# (candidate|master): (.*?)"
                      r"(?: @ \S+, sources ([0-9a-f]+))?$")


def read_session(path):
    """A saved --cost master output: (its "# " header lines, its method
    {reps, nice, compiler, master, session, candidate_src, master_src},
    each None where the header lacks it (the *_src from tree_id's
    sources hash), and {kernel: candidate / master, or None where a run
    failed})."""
    head, rs = [], {}
    meta = {"reps": None, "nice": None, "compiler": None, "master": None,
            "session": None, "candidate_src": None, "master_src": None}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            m = COSTROW.match(line)
            if m:
                rs[m.group(1)] = float(m.group(2)) if m.group(2) else None
                continue
            m = BESTLINE.match(line)
            if m:
                meta["reps"], meta["nice"] = int(m[1]), int(m[2])
            m = COSTLINE.match(line)
            if m:
                meta["compiler"] = m[1]
            m = TREELINE.match(line)
            if m:
                if m[1] == "master":
                    meta["master"] = m[2]
                meta[f"{m[1]}_src"] = m[3]
            if line.startswith("# session: "):
                meta["session"] = line[len("# session: "):]
            if line.startswith(("# best of", "# --cost", "# master:",
                                "# session:", "# candidate:")):
                head.append(line)
    if not any(h.startswith("# --cost master:") for h in head) or not rs:
        die(f"{path}: not the output of --cost master")
    return head, meta, rs


def gate_method(paths, metas, sessions):
    """Why these sessions cannot be judged by the gate, or None: it takes
    three distinct sessions of one compiler on one host, of one candidate
    against one master, each best of GATE_REPS at niceness 0 (§10.3).
    Distinct: other files, other "# session:" ids where both have one
    (outputs before M8 have none), and other rows, since two sessions
    printing the same ratio to 4 decimals on every kernel are one session
    copied. One candidate and one master: each session's "# candidate:"
    and "# master:" lines carry tree_id's sources hash, and these agree,
    so sessions of two candidate builds, or of one master path before and
    after its checkout moved, are refused, as are outputs that predate
    the hashes and so cannot show either, and a tree against itself."""
    why = []
    real = [os.path.realpath(p) for p in paths]
    if len(set(real)) != len(real):
        why.append("a session is given twice")
    for i in range(len(metas)):
        for j in range(i + 1, len(metas)):
            a, b = metas[i]["session"], metas[j]["session"]
            if a is not None and a == b:
                why.append(f"s{i+1} and s{j+1} are one session ({a})")
            elif sessions[i] == sessions[j]:
                why.append(f"s{i+1} and s{j+1} have the same rows, a "
                           f"session copied")
    for i, m in enumerate(metas, 1):
        if m["reps"] != GATE_REPS:
            why.append(f"s{i} is best of {m['reps']}, not {GATE_REPS}")
        if m["nice"] != 0:
            why.append(f"s{i} ran at niceness {m['nice']}, not 0")
        for t in ("compiler", "master"):
            if m[t] is None:
                why.append(f"s{i} names no {t}")
        for t in ("candidate", "master"):
            if m[f"{t}_src"] is None:
                why.append(f"s{i} names no {t} sources hash (an output "
                           f"from before run.py printed them)")
        if (m["candidate_src"] is not None and
                m["candidate_src"] == m["master_src"]):
            why.append(f"s{i} times one tree against itself")
    for key, what in (("compiler", "compiler or host"),
                      ("master", "master"),
                      ("candidate_src", "candidate sources"),
                      ("master_src", "master sources")):
        vals = {m[key] for m in metas}
        if len(vals) > 1:
            why.append(f"the sessions' {what} differ: "
                       f"{', '.join(sorted(map(str, vals)))}")
    return "; ".join(why) if why else None


def session_geomean(rs):
    """A session's geomean over the G-perf set, to RDIGITS decimals, or
    None if a kernel of the set failed or didn't run."""
    if any(rs.get(k) is None for k in gperf()):
        return None
    return round(geomean([rs[k] for k in gperf()]), RDIGITS)


def median(sessions, k):
    """Kernel k's median over the sessions, or None if one lacks it."""
    rs = sorted(s[k] for s in sessions if s.get(k) is not None)
    return rs[len(rs)//2] if len(rs) == len(sessions) else None


def gate(sessions, why=None):
    """The gate's verdict line over GATE_SESSIONS sessions, each {kernel:
    ratio, or None}. A kernel that failed in a session, or that only some
    of them ran, fails it. why, from gate_method, refuses a verdict."""
    gmax = COSTS["master"][2]
    head = (f"# §10.3's regression gate, geomean <= {gmax:.2f}x in each of "
            f"{GATE_SESSIONS} sessions,\n#   every kernel's median <= "
            f"{GATE_KERNEL:.2f}x")
    if len(sessions) != GATE_SESSIONS:
        return (f"{head}: no verdict ({len(sessions)} sessions given, it "
                f"takes {GATE_SESSIONS})")
    if why:
        return f"{head}: no verdict ({why})"
    names = [k for k, _, _ in KERNELS if any(k in rs for rs in sessions)]
    left = [k for k in gperf() if k not in names]
    if left:
        return f"{head}: no verdict ({', '.join(left)} not run)"
    bad = []
    med = {k: median(sessions, k) for k in names}
    for i, g in enumerate(map(session_geomean, sessions), 1):
        if g is not None and g > gmax:
            bad.append(f"s{i}'s geomean {g:.{RDIGITS}f}x")
    for k in names:
        if med[k] is None:
            bad.append(f"{k} not measured in every session")
        elif med[k] > GATE_KERNEL:
            bad.append(f"{k}'s median {med[k]:.{RDIGITS}f}x")
    if bad:
        return f"{head}: FAIL ({', '.join(bad)})"
    worst = max(names, key=lambda k: med[k])
    watch = [k for k in names if med[k] > GATE_WATCH]
    return (f"{head}: PASS (worst median {worst} {med[worst]:.{RDIGITS}f}x"
            + (f"; watch, above {GATE_WATCH:.2f}x: {', '.join(watch)}"
               if watch else "") + unrun(names) + ")")


def combine(args):
    """--sessions: the gate over saved --cost master outputs."""
    sessions, metas = [], []
    for i, path in enumerate(args.sessions, 1):
        head, meta, rs = read_session(path)
        print(f"# session {i}: {path}")
        for h in head:
            print(f"#   {h[2:]}")
        sessions.append(rs)
        metas.append(meta)
    names = []
    for rs in sessions:
        names += [k for k in rs if k not in names]

    def row(name, cells):
        print(f"{name:<9} " + " ".join(
            f"{c:.{RDIGITS}f}x" if c else f"{'-':>7}" for c in cells))
    print(f"{'kernel':<9} " + " ".join(
        f"{h:>7}" for h in [f"s{i}" for i in range(1, len(sessions) + 1)]
        + ["median"]))
    for k in names:
        row(label(k), [s.get(k) for s in sessions] + [median(sessions, k)])
    row("geomean", map(session_geomean, sessions))
    line = gate(sessions, gate_method(args.sessions, metas, sessions))
    print(line)
    return 0 if ": PASS (" in line else 1


LOADLINE = re.compile(r"^load: +([\d.]+) s \(([\d.]+) MB/s", re.M)


def load(args):
    """--load: load time over the ladder, and MB/s on big."""
    bd = os.path.join(args.build_dir, "swashm")
    # The modules are made here even for --host: bigwasm's bytes depend
    # only on its arguments.
    build_swashm(bd, args.cxx, targets=("swashm-bigwasm",))
    gen = os.path.join(bd, "bench", "swashm-bigwasm")
    ldir = os.path.join(args.build_dir, "load")
    os.makedirs(ldir, exist_ok=True)
    mods = []
    for nf in LADDER:
        path = os.path.join(ldir, f"big-{nf}.wasm")
        check([gen, str(nf), path])
        mods.append((nf, path, os.path.getsize(path)))
    if REMOTE:
        stage_remote(args, wasm3=False,
                     files=[(p, f"load/big-{nf}.wasm") for nf, p, _ in mods])
        exe = "swashm-bench.exe"
        mods = [(nf, f"load/big-{nf}.wasm", size) for nf, _, size in mods]
    else:
        exe = args.swashm or build_swashm(bd, args.cxx)

    header(args)
    print("# --load: swashm_load on bigwasm modules (smith's, merged), "
          "best of --reps\n#   processes, each the mean of loads over "
          "about 20 ms")
    best = {}
    errors = []
    for _ in range(args.reps):
        for nf, path, _ in mods:
            _, status, out = run_cpu([exe, "--load-only"] +
                                     args.swashm_args.split() + [path])
            m = LOADLINE.search(out)
            if status or not m:
                errors.append(f"{path}: {out.strip()}")
                continue
            t = float(m.group(1))
            best[nf] = min(best.get(nf, t), t)
    for err in errors:
        print(f"run.py: {err}", file=sys.stderr)
    if REMOTE:
        check_core()
    if errors:
        return 1

    if args.markdown:
        print("| functions | bytes | load s | ns/byte | MB/s |")
        print("|---:|---:|---:|---:|---:|")
    else:
        print(f"{'functions':>9} {'bytes':>9} {'load s':>11} "
              f"{'ns/byte':>8} {'MB/s':>7}")
    nsb = {}
    for nf, path, size in mods:
        t = best[nf]
        nsb[nf] = t * 1e9 / size
        mbs = size / t / 1e6
        if args.markdown:
            print(f"| {nf} | {size} | {t:.6f} | {nsb[nf]:.1f} | "
                  f"{mbs:.1f} |")
        else:
            print(f"{nf:>9} {size:>9} {t:>11.6f} {nsb[nf]:>8.1f} "
                  f"{mbs:>7.1f}")
    lin = max(nsb.values()) / min(nsb.values())
    bigsize = mods[-1][2]
    bigmbs = bigsize / best[BIGFUNCS] / 1e6
    verdict = "PASS" if lin <= 2 and bigmbs >= 10 else "FAIL"
    print(f"# M5 target, ns/byte within 2x from {mods[0][2]} B to "
          f"{bigsize} B and >= 10 MB/s on big: {verdict} (spread "
          f"{lin:.2f}x, big {bigmbs:.1f} MB/s)")
    print("# the verifier's share: bench/vshare.py (smithbig.wasm is "
          "this big)")
    return 0


# --host's swashm-bench builds: variant name, g++ flags. "" is the
# default build, swashm-bench.exe; the others are swashm-bench-NAME.exe.
REMOTE_BUILDS = {
    "":       "-O2",
    "nofuel": "-O2 -DSWASHM_BENCH_NOFUEL",
    "O0":     "-O0",
    "master": "-O2",
}


def keep(t):
    """tarfile filter: no dot files or objects."""
    name = os.path.basename(t.name)
    return None if name.startswith(".") or name.endswith(".o") else t


def send_remote(tarpath, script):
    """scp tarpath to REMOTE's staging directory under %TMP%, unpack it
    there and run script, a w64devkit sh script, in it; print its
    "remote:" lines. The script goes on stdin by itself, the archive by
    scp, never both through one stdin (~/.claude/test-hosts.md). The
    directory is deleted first, from under another run if there is one,
    so the core is checked before."""
    host, _, rdir = REMOTE
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", rdir):
        die(f"--remote-dir {rdir}: expected a name")
    check_core()
    check(["scp", "-q", "-o", "BatchMode=yes", tarpath,
           f"{host}:AppData/Local/Temp/{rdir}.tar"])
    full = f"""set -e
export PATH="$HOME/w64devkit/bin:$PATH"
cd "$TMP"
rm -rf {rdir}
mkdir {rdir}
cd {rdir}
tar xf ../{rdir}.tar
echo "remote: $(g++ --version | head -n 1)"
gcc -O2 -o wintime.exe bench/wintime.c
""" + script + "echo remote: built\n"
    out = check(ssh(host) + ["w64devkit\\bin\\sh.exe -l -s"],
                input=full.encode(), stdin=None)
    for line in out.splitlines():
        if line.startswith("remote:"):
            print("#", line)


def check_core():
    """Before and after a remote session: no other benchmark pinned to
    our core.
    Lists wintime.exe (tasklist) and every process with an affinity
    narrower than the machine; stops if one includes --pin or its
    hyper-threading sibling (pin ^ 1, P-cores on the i9-12900). An empty
    list would look idle, so each answer needs a sign that the command
    ran: tasklist lists itself, and the other prints "listed" last."""
    host, pin, _ = REMOTE

    def answer(cmd, sign):
        r = subprocess.run(ssh(host) + [cmd], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT,
                           stdin=subprocess.DEVNULL, text=True)
        lines = r.stdout.splitlines()
        if r.returncode == 255 or not any(l.startswith(sign) for l in lines):
            die(f"cannot tell what runs on {host}: "
                f"{' '.join(lines[-3:]) or 'no answer'}")
        return lines
    wt = [l for l in answer("tasklist /fo csv /nh", '"tasklist.exe"')
          if l.startswith('"wintime.exe"')]
    mine = (1 << pin) | (1 << (pin ^ 1))
    pinned = []
    for line in answer(
            'powershell -NoProfile -Command "$all = [int64][math]::Pow(2, '
            '[Environment]::ProcessorCount) - 1; Get-Process -ErrorAction '
            'SilentlyContinue | ForEach-Object { try { $a = [int64]'
            '$_.ProcessorAffinity; if ($a -and $a -ne $all) '
            '{ \\"$($_.Name) $($_.Id) $a\\" } } catch {} }; '
            "'listed'\"", "listed"):
        f = line.split()
        if len(f) == 3 and f[2].isdigit():
            pinned.append((f[0], f[1], int(f[2])))
    clash = [p for p in pinned if p[2] & mine]
    names = ", ".join(f"{n} {i} mask {m:#x}" for n, i, m in pinned)
    print(f"# tasklist on {host}: {len(wt)} wintime.exe running; pinned "
          f"processes: {names or 'none'}")
    if clash:
        die(f"logical processor {pin} or {pin ^ 1} is taken: "
            f"{', '.join(f'{n} {i}' for n, i, _ in clash)}; pick another "
            f"--pin")


def stage_remote(args, builds=("",), wasm3=True, files=()):
    """Copy the sources to the host and build there: the swashm-bench
    variants named in builds (REMOTE_BUILDS), wasm3, wasm3host and the
    natives when wasm3, and wintime. files are (local path, path in the
    staging directory) pairs to copy too."""
    _, _, rdir = REMOTE
    os.makedirs(args.build_dir, exist_ok=True)
    tarpath = os.path.join(args.build_dir, f"{rdir}.tar")
    src3 = args.wasm3_src

    with tarfile.open(tarpath, "w") as t:
        t.add(os.path.join(ROOT, "src"), "src", filter=keep)
        t.add(os.path.join(ROOT, "swashm.h"), "swashm.h")
        for f in ("swashm-bench.cpp", "wasm3host.c", "wintime.c"):
            t.add(os.path.join(HERE, f), f"bench/{f}")
        for f in sorted(os.listdir(KDIR)):
            if f.endswith((".c", ".cpp", ".h", ".wasm")):
                t.add(os.path.join(KDIR, f), f"bench/kernels/{f}")
        if wasm3:
            t.add(os.path.join(ROOT, SELF_MODULE), SELF_MODULE)
            t.add(os.path.join(src3, "source"), "wasm3/source", filter=keep)
            for f in ("main.c", "spectest.wasm.h"):
                t.add(os.path.join(src3, "platforms", "app", f),
                      f"wasm3/{f}")
        for local, there in files:
            t.add(local, there)
        if "master" in builds:
            m = args.against
            t.add(os.path.join(m, "src"), "master/src", filter=keep)
            t.add(os.path.join(m, "swashm.h"), "master/swashm.h")
            t.add(os.path.join(m, "bench", "swashm-bench.cpp"),
                  "master/bench/swashm-bench.cpp")
    script = """base="-fno-exceptions -fno-rtti -fno-threadsafe-statics
      -fno-stack-protector -ffp-contract=off -fno-math-errno"
"""
    for b in builds:
        sfx = f"-{b}" if b else ""
        fl = REMOTE_BUILDS[b]
        d = "master/" if b == "master" else ""     # --against's tree
        script += f"""g++ -std=c++20 {fl} $base -I./{d} -c -o swashm{sfx}.o \\
    {d}src/swashm.cpp
g++ -std=c++20 {fl} $base -I./{d} -o swashm-bench{sfx}.exe \\
    {d}bench/swashm-bench.cpp swashm{sfx}.o
echo "remote: swashm-bench{sfx}.exe: g++ {fl}"
"""
    if not wasm3:
        send_remote(tarpath, script)
        return
    script += f'self="{" ".join(SELF_FLAGS)}"\n'
    script += """w3="-O3 -march=native -fomit-frame-pointer -fno-stack-check
    -fno-stack-protector -fno-asynchronous-unwind-tables -Dd_m3HasTracer
    -Dd_m3HasWASI -Dd_m3GuardedMemory=0 -Iwasm3/source"
gcc $w3 -c wasm3/source/*.c
gcc $w3 -o wasm3.exe wasm3/main.c m3_*.o -lm -Wl,--stack,8388608
gcc $w3 -o wasm3host.exe bench/wasm3host.c m3_*.o -lm -Wl,--stack,8388608
for k in bench/kernels/*.c bench/kernels/*.cpp; do
    f=$(basename $k)
    case $f in
    native.c) continue;;
    *.cpp)    cxx=$self;;
    *)        cxx=;;
    esac
    gcc -O2 -ffp-contract=off $cxx -DKERNEL="\\"$f\\"" \\
        -o native-${f%.*}.exe bench/kernels/native.c
done
"""
    send_remote(tarpath, script)


def loadargs(args):
    """swashm-bench's arguments for --loads."""
    return ["--loads", str(args.loads)] if args.loads else []


def selftest():
    """--self-test: the verdicts and the cache check on made-up data,
    without building or timing anything (CTest bench/run.py)."""
    import contextlib
    import io
    import tempfile
    errs = []

    def want(got, *parts):
        if got is None or not all(p in got for p in parts):
            errs.append(f"{got!r} lacks {parts!r}")
    allg = gperf()
    every = {k: 1.01 for k in allg} | {"simd": 1.02, "hostcall": 1.05}
    names = allg + ["simd", "hostcall"]
    # Every kernel ran and passed.
    want(judge("M5", every, names, [], 1.03, 1.10, 3), ": PASS (geomean")
    # A failed kernel is a FAIL, in each mode, wherever it is.
    for k in ("sha256", "simd", "hostcall"):
        rs = {j: r for j, r in every.items() if j != k}
        want(judge("M5", rs, names, [k], 1.03, 1.10, 3),
             ": FAIL (", f"{k} failed")
        want(judge("M5", rs, names, [k], None, 5.0, 3), ": FAIL (")
        want(judge("M5", rs, allg, [k], 1.0, 1.25, 2), ": FAIL (")
    # O0 on two kernels, one of them failing.
    want(judge("M5", {"fib": 2.8}, ["fib", "sha256"], ["sha256"], None,
               5.0, 3), "every kernel <= 5.00x: FAIL (sha256 failed)")
    # A subset judges every kernel but not the geomean.
    got = judge("M5", {"vm": 1.08, "fib": 1.02}, ["vm", "fib"], [], 1.03,
                1.10, 3)
    want(got, "every kernel <= 1.10x: PASS (worst vm", "2 of the 10")
    if "geomean <=" in got.split(":")[0]:
        errs.append(f"subset judged a geomean: {got}")
    want(judge("M5", {"fib": 1.0}, ["fib"], [], 1.02, None, 3),
         "no verdict", "1 of the 10")
    # A target without a geomean says how many it left out, too.
    default = [k for k, _, _ in KERNELS if by_default(k)]
    want(judge("M5", {"fib": 1.0}, ["fib"], [], None, 5.0, 3,
               unrun(["fib"])),
         f"PASS (worst fib 1.000x; {len(default) - 1} not run)")
    if unrun(default):
        errs.append(f"unrun: every kernel, but {unrun(default)!r}")
    # Over the limit.
    want(judge("M5", every | {"vm": 1.11}, names, [], 1.03, 1.10, 3),
         ": FAIL (geomean", "worst vm 1.110x")
    want(judge("M5", every | {"hostcall": 1.2}, names, [], 1.03, 1.10, 3),
         ": FAIL (", "worst hostcall")
    # --gc: the field-access kernels within 1.30x of their twins; the
    # reported ones never fail the verdict on their ratio.
    gcr = {k: 1.1 for k in GC_KERNELS} | {"gc_alloc": 3.0}
    judged = sorted(GC_JUDGED)
    want(gc_verdict(gcr, judged, []), ": PASS (worst")
    want(gc_verdict(gcr | {"gc_aos": 1.31}, judged, []),
         ": FAIL (worst gc_aos 1.31x")
    want(gc_verdict(gcr, judged, ["gc_cast"]), ": FAIL (gc_cast failed")
    # --gc --against (M12): the allocation kernels' geomean against
    # master at most 0.85, each access kernel at most 1.03
    rm = {k: 1.0 for k in GC_KERNELS} | {"gc_alloc": 0.5, "gc_tree": 0.8,
                                         "gc_young": 0.9}
    want(gc_alloc_verdict(rm, []), ": PASS (geomean 0.711x")
    want(gc_alloc_verdict(rm | {"gc_tree": 1.6}, []),
         ": FAIL (geomean 0.896x")
    want(gc_alloc_verdict({k: v for k, v in rm.items() if k != "gc_young"},
                          []), ": no verdict (gc_young not run")
    want(gc_alloc_verdict(rm, ["gc_tree"]), ": FAIL (gc_tree failed")
    want(gc_alloc_verdict(rm, ["gc_cast"]), ": PASS")
    want(gc_access_verdict(rm, []), ": PASS (worst gc_aos 1.000x")
    want(gc_access_verdict(rm | {"gc_refs": 1.031}, []),
         ": FAIL (worst gc_refs 1.031x")
    want(gc_access_verdict(rm | {"gc_refs": 1.03}, []), ": PASS")
    want(gc_access_verdict({"gc_cast": 1.01}, []),
         ": PASS (worst gc_cast 1.010x; 5 not run")
    want(gc_access_verdict({}, []), ": no verdict")
    want(gc_access_verdict(rm, ["gc_aos"]), ": FAIL (gc_aos failed")
    want(gc_verdict(gcr, ["gc_tree"], []), "PASS", "4 not run")
    want(gc_verdict(gcr, [], []), "no verdict")
    for k in GC_KERNELS:
        if (k + "_lin" not in {j for j, _, _ in KERNELS} or
                not os.path.exists(os.path.join(KDIR, f"{k}.wat")) or
                not os.path.exists(os.path.join(KDIR, f"{k}_lin.wat")) or
                not os.path.exists(os.path.join(KDIR, f"{k}.c"))):
            errs.append(f"{k}: no twin, .wat or native reference")
    if GC_JUDGED - GC_KERNELS or any(by_default(k) for k in
                                      GC_KERNELS | LIN_KERNELS):
        errs.append("the GC kernel sets disagree")
    # The regression gate: each session's geomean within 1.03x, and each
    # kernel's median over the three within 1.10x.
    even = {k: 1.0 for k in allg} | {"tailcall": 1.0}
    s1 = even | {"vm": 1.12, "fib": 1.01}
    s2 = even | {"vm": 1.04, "fib": 1.06}
    s3 = even | {"vm": 1.09, "fib": 1.01}
    want(gate([s1, s2, s3]), ": PASS (worst median vm 1.0900x; watch",
         f"1.05x: vm{unrun(even)})")
    want(gate([{k: 1.0 for k in default}] * 3), ": PASS (worst median",
         "1.0000x)")
    want(gate([s1, s2, s1]), ": FAIL (vm's median 1.1200x)")
    want(gate([s | {"tailcall": 1.11} for s in (s1, s2, s3)]),
         ": FAIL (tailcall's median 1.1100x)")
    # Every kernel 4.5% slower passes each kernel's limit, not the
    # geomean's. One such session is enough.
    slow = {k: 1.045 for k in even}
    want(gate([slow] * 3), ": FAIL (s1's geomean 1.0450x, s2's", "s3's")
    want(gate([even, slow, even]), ": FAIL (s2's geomean 1.0450x)")
    want(gate([{k: 1.03 for k in even}] * 3), ": PASS")
    want(gate([{k: 1.0301 for k in even}] * 3), ": FAIL")
    want(gate([s2, s3, s3 | {"fib": None}]),
         ": FAIL (fib not measured in every session)")
    want(gate([s2, s3, {k: r for k, r in s3.items() if k != "tailcall"}]),
         ": FAIL (tailcall not measured in every session)")
    want(gate([{"vm": 1.0, "fib": 1.0}] * 3), ": no verdict (sieve, ")
    want(gate([s2, s3]), "no verdict (2 sessions")
    want(gate([s1, s2, s3], "why"), "no verdict (why)")
    # Its preconditions on the sessions' headers.
    good = {"reps": 11, "nice": 0, "compiler": "g++-16", "master": "/m",
            "session": None, "candidate_src": "c0ffee",
            "master_src": "beef"}
    rows = [s1, s2, s3]
    for c in ("g++-16", "clang++", "g++ on biron.local"):
        got = gate_method(["a", "b", "c"], [good | {"compiler": c}] * 3,
                          rows)
        if got:
            errs.append(f"gate_method refused good sessions: {got}")
    ids = [good | {"session": f"2026-12-11T10:0{i}:00 pid {i}"}
           for i in range(3)]
    got = gate_method(["a", "b", "c"], ids, rows)
    if got:
        errs.append(f"gate_method refused sessions with ids: {got}")
    # One session in three files: the same id, or the same rows.
    want(gate_method(["a", "b", "c"], [ids[0], ids[1], ids[0]], rows),
         "s1 and s3 are one session")
    want(gate_method(["a", "b", "c"], [good] * 3, [s1, s2, s1]),
         "s1 and s3 have the same rows")
    want(gate_method(["a", "b", "c"], ids, [s1, s2, s2]),
         "s2 and s3 have the same rows")
    for paths, change, part in (
            (["a", "a", "c"], {}, "given twice"),
            (["a", "b", "./a"], {}, "given twice"),
            (["a", "b", "c"], {"reps": 5}, "best of 5, not 11"),
            (["a", "b", "c"], {"nice": 9}, "niceness 9, not 0"),
            (["a", "b", "c"], {"compiler": None}, "names no compiler"),
            (["a", "b", "c"], {"compiler": "g++ on biron.local"},
             "compiler or host differ"),
            (["a", "b", "c"], {"master": "/n"}, "master differ"),
            (["a", "b", "c"], {"master": None}, "names no master"),
            # Other candidate sources (round 2's build and round 3's),
            # or master's checkout moved under one path.
            (["a", "b", "c"], {"candidate_src": "c0ffef"},
             "candidate sources differ"),
            (["a", "b", "c"], {"master_src": "beee"},
             "master sources differ"),
            (["a", "b", "c"], {"candidate_src": None},
             "s3 names no candidate sources hash"),
            (["a", "b", "c"], {"master_src": None},
             "s3 names no master sources hash"),
            (["a", "b", "c"], {"master_src": "c0ffee"},
             "s3 times one tree against itself")):
        got = gate_method(paths, [good, good, good | change], rows)
        want(got, part)
    # The idle check on a remote host's load samples.
    if host_busy(["68", "2", "3"]) or host_busy(["0", "1", "4"]):
        errs.append("host_busy: a quiet sample read busy")
    want(host_busy(["87", "40", "29"]), "busy")
    want(host_busy(["?", "?", "?"]), "did not report")
    want(host_busy(["87", "?", "29"]), "busy")
    if host_busy(["2", "?", "1"]):
        errs.append("host_busy: one unread sample read busy")
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "s.txt")
        with open(path, "w", encoding="utf-8") as f:
            f.write("# best of 11 CPU times (s); load average 1.00; "
                    "niceness 0; 1 swashm load per run\n"
                    "# --cost master: candidate against master, swashm "
                    "built by g++-16; the two alternate run by run\n"
                    "# candidate: /c @ 0123456789ab, sources c0ffee\n"
                    "# master: /m @ ba9876543210+dirty, sources beef\n"
                    f"{'vm':<9} {30000:>8} {'1.243':>9} {'1.255':>9} "
                    f"{'1.010x':>8}\n"
                    f"{'fib':<9} {35:>8} {'0.080':>9} {'0.084':>9} "
                    f"{'1.0504x':>8}\n"
                    f"{'simd*':<9} {4000:>8} {'0.100':>9} {'-':>9} "
                    f"{'-':>8}\n")
        _, meta, rs = read_session(path)
        if rs != {"vm": 1.01, "fib": 1.0504, "simd": None}:
            errs.append(f"read_session: {rs}")
        if meta != good:
            errs.append(f"read_session: {meta}")
        # The same file three times gives no verdict.
        args = argparse.Namespace(sessions=[path] * 3)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = combine(args)
        if rc == 0 or "no verdict (a session is given twice" not in \
                out.getvalue():
            errs.append(f"combine on one file thrice: {out.getvalue()!r}")
        # Three copies of it, under other names, give none either.
        paths = []
        for n in "abc":
            paths.append(os.path.join(d, f"{n}.txt"))
            shutil.copyfile(path, paths[-1])
        args = argparse.Namespace(sessions=paths)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = combine(args)
        if rc == 0 or "no verdict (s1 and s2 have the same rows" not in \
                out.getvalue():
            errs.append(f"combine on three copies: {out.getvalue()!r}")
        # The session line written by --cost master is read back.
        with open(paths[0], "a", encoding="utf-8") as f:
            f.write("# session: 2026-12-11T10:00:00 pid 1\n")
        if read_session(paths[0])[1]["session"] != \
                "2026-12-11T10:00:00 pid 1":
            errs.append("read_session: no session id")
        # An output from before the hashes names master by path alone,
        # and gets no verdict.
        with open(path, encoding="utf-8") as f:
            old = [x for x in f if not x.startswith("# candidate:")]
        old = "".join(old).replace(" @ ba9876543210+dirty, sources beef",
                                   "")
        with open(path, "w", encoding="utf-8") as f:
            f.write(old)
        meta = read_session(path)[1]
        if (meta["master"], meta["master_src"],
                meta["candidate_src"]) != ("/m", None, None):
            errs.append(f"read_session: an old output: {meta}")
    # Made-up timings through --cost master: a slower candidate reads as
    # slower, fails its session, and is slower still when read back, every
    # kernel whatever its mark. The arms' runs vary, so that only the best
    # ones have the right ratio.
    if os.name == "posix":
        names = [k for k, _, _ in KERNELS]
        table = read_kernels()
        ns = argparse.Namespace(
            cost="master", against=ROOT, build_dir="b", cxx="c++", reps=3,
            loads=1, load=False, swashm_args="", markdown=False)
        saved = {f: globals()[f] for f in ("run_cpu", "build_swashm")}
        with tempfile.TemporaryDirectory() as d:
            for slow in (1.045, 0.9):
                noise = {}

                def fake(cmd):
                    k = os.path.basename(cmd[-2])[:-5]
                    if cmd[-1] != str(table[k][0]):
                        return 0.1, 0, f"checksum: {table[k][3]}\n"
                    master = "swashm-master" in cmd[0]
                    t = noise.setdefault((k, cmd[0]), [1.1, 1.0, 1.3] if
                                         master else [1.2, 1.4, 1.0]).pop()
                    return (t * (0.2 if master else 0.2 * slow), 0,
                            f"checksum: {table[k][1]}\n")
                globals()["run_cpu"] = fake
                globals()["build_swashm"] = lambda b, *_, **__: b
                out = io.StringIO()
                with contextlib.redirect_stdout(out):
                    cost(ns, names, table)
                got = out.getvalue()
                want(got, f"geomean <= 1.03x: {'FAIL' if slow > 1 else 'PASS'}"
                          f" (geomean {slow:.4f}x", "best of 11 at",
                     f"x{unrun(names)})")
                path = os.path.join(d, "s")
                with open(path, "w", encoding="utf-8") as f:
                    f.write(got)
                rs = read_session(path)[2]
                if rs != {k: slow for k in names}:
                    errs.append(f"cost: {slow} read back as {rs}")
            # One kernel by name isn't "every kernel": its verdict says so.
            ns.cost = "O0"
            noise.clear()
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                cost(ns, ["fib"], table)
            want(out.getvalue(), "every kernel <= 5.00x: PASS (worst fib",
                 f"x{unrun(['fib'])})")
            # --load: one failed load in a rep is a failure, whatever the
            # other reps say.
            ns.load, ns.swashm, ns.build_dir, calls = True, None, d, []
            ns.swashm_args = "--debug"

            def fake(cmd):
                calls.append(cmd)
                bad = len(calls) == 3
                return 0.1, int(bad), "" if bad else \
                    "load:     0.000100 s (99.0 MB/s, mean of 9 loads)\n"

            def generate(cmd):
                with open(cmd[-1], "wb") as f:
                    f.write(bytes(int(cmd[1])))
            saved["check"] = check
            globals().update(run_cpu=fake, check=generate)
            with contextlib.redirect_stdout(io.StringIO()), \
                    contextlib.redirect_stderr(io.StringIO()):
                if load(ns) != 1:
                    errs.append("load: a failed load passed")
            if calls[0][1:3] != ["--load-only", "--debug"]:
                errs.append(f"load: --swashm-args not in {calls[0]}")
            # Only the native selfload may return another checksum.
            globals()["run_cpu"] = lambda cmd: (0.1, 0, "checksum: 5\n")
            for k, e, ok in (("selfload", "native", True),
                             ("selfload", "swashm", False),
                             ("fib", "native", False)):
                bad = []
                measure({e: lambda k, n: []}, k, 1, 7, 1, bad)
                if ok != (not bad):
                    errs.append(f"measure: {e} {k}, checksum 5 for 7: {bad}")
        globals().update(saved)
    # An option that the mode would ignore is refused.
    for argv, part in (
            ("--cost fuel --swashm x", "--cost builds both"),
            ("--cost master --against x --swashm y", "--cost builds both"),
            ("--gc --against x --swashm y", "--against builds both"),
            ("--cost slice --only swashm", "--cost takes no --only"),
            ("--cost fuel --target M5", "--cost takes no --target"),
            ("--load --wasm3 x", "--load takes no --wasm3"),
            ("--load --loads 0", "--load takes no --loads"),
            ("--load fib", "--load takes no kernels"),
            ("--load --cost fuel", "separate modes"),
            ("--gc --cost O0", "separate modes"),
            ("--build-kernels --cost O0", "separate modes"),
            ("--sessions a b c --cost fuel", "separate modes"),
            ("--sessions a b c --nice 5", "--sessions takes no --nice"),
            ("--sessions a b c --host h", "--sessions takes no --host"),
            ("fib --sessions a b c", "--sessions takes no kernels"),
            ("--gc --markdown", "--gc takes no --markdown"),
            ("--only native --swashm-args=--debug", "takes no --swashm-args"),
            ("--only swashm --wasm3 x", "--only swashm takes no --wasm3"),
            ("--only swashm --target M5", "takes no --target"),
            ("--host h --cxx x", "with --host takes no --cxx"),
            ("--host h --swashm x", "with --host takes no --swashm"),
            ("--cost O0 --pin 4", "go with --host"),
            ("--cost master", "needs --against"),
            ("--reps 0", "--reps"), ("--loads -1", "--loads"),
            ("--gcyoung 9", "takes no --gcyoung")):
        want(misuse(parser().parse_args(argv.split())), part)
    for argv in ("", "fib --only swashm --swashm x --loads 0",
                 "--only wasm3 --wasm3-src x", "--target M5 --cxx x --cc x",
                 "--gc --swashm x", "--load --swashm x --swashm-args=--debug",
                 "--cost master --against x vm --markdown --nice 5",
                 "--gc --against x --gcyoung 9 --host h --pin 4",
                 "--host h --remote-dir d --only swashm --wasm3-src x",
                 "--load --host h --cxx x", "--sessions a b c",
                 "--build-kernels fib --wasm-cc x --cc x"):
        got = misuse(parser().parse_args(argv.split()))
        if got:
            errs.append(f"misuse: {argv!r}: {got}")
    # main asks it before it does anything.
    saved = {f: globals()[f] for f in ("combine", "load")}
    argv = sys.argv
    globals().update(combine=lambda _: 0, load=lambda _: 0)
    for a in ("--sessions a --reps 9", "--load fib"):
        sys.argv = argv[:1] + a.split()
        try:
            with contextlib.redirect_stderr(io.StringIO()):
                got = main()
        except SystemExit as e:
            got = e.code
        if got != 2:
            errs.append(f"main: {a}: status {got}")
    sys.argv = argv
    globals().update(saved)
    # tree_id tells sources apart, whatever their path, and ignores
    # what stage_remote would not copy.
    with tempfile.TemporaryDirectory() as d:
        trees = []
        for n in "ab":
            t = os.path.join(d, n)
            os.makedirs(os.path.join(t, "src"))
            for f, text in (("src/x.cpp", "int x;"), ("swashm.h", "")):
                with open(os.path.join(t, f), "w") as fh:
                    fh.write(text)
            trees.append(t)
        ia = tree_id(trees[0])
        if not re.fullmatch(r"\S+, sources [0-9a-f]{16}", ia):
            errs.append(f"tree_id: {ia!r}")
        if tree_id(trees[1]) != ia:
            errs.append("tree_id: one source tree, two ids")
        with open(os.path.join(trees[1], "src", "x.o"), "w") as fh:
            fh.write("obj")
        if tree_id(trees[1]) != ia:
            errs.append("tree_id: counted an object file")
        with open(os.path.join(trees[1], "src", "x.cpp"), "w") as fh:
            fh.write("int y;")
        if tree_id(trees[1]) == ia:
            errs.append("tree_id: an edit kept the id")
        m = TREELINE.match(f"# candidate: {trees[0]} @ {ia}")
        if not m or m[2] != trees[0] or m[3] != ia[-16:]:
            errs.append("TREELINE: tree_id's line not read back")
    # A tree configured with clang refuses g++, and takes a new flag.
    with tempfile.TemporaryDirectory() as d:
        with open(os.path.join(d, "CMakeCache.txt"), "w") as f:
            f.write("CMAKE_CXX_COMPILER:STRING=/opt/llvm/bin/clang++\n"
                    "CMAKE_BUILD_TYPE:STRING=Release\n")
        cache = read_cache(d)
        c, o = stale_defs(cache, {"CMAKE_CXX_COMPILER": "/usr/bin/g++-16",
                                  "CMAKE_BUILD_TYPE": "Release"})
        if [x[0] for x in c] != ["CMAKE_CXX_COMPILER"] or o:
            errs.append(f"stale_defs: {c} {o}")
        c, o = stale_defs(cache, {"CMAKE_CXX_COMPILER":
                                  "/opt/llvm/bin/clang++",
                                  "CMAKE_BUILD_TYPE": "O0"})
        if c or [x[0] for x in o] != ["CMAKE_BUILD_TYPE"]:
            errs.append(f"stale_defs: {c} {o}")
        # The compiler upgraded in place, a new version behind one path:
        # the tree is refused, and a native reference built again.
        if os.name == "posix":
            cc = os.path.join(d, "clang++")
            files = os.path.join(d, "CMakeFiles", "4.5.2")
            os.makedirs(files)
            with open(os.path.join(files, "CMakeCXXCompiler.cmake"),
                      "w") as f:
                f.write('set(CMAKE_CXX_COMPILER_VERSION "23.1.6")\n')
            open(os.path.join(d, "build.ninja"), "w").close()
            with open(os.path.join(d, "CMakeCache.txt"), "w") as f:
                f.write(f"CMAKE_CXX_COMPILER:STRING={cc}\n"
                        f"CMAKE_HOME_DIRECTORY:INTERNAL={d}\n")
            for patch, stale in (("6", None),
                                 ("8", (cc, "23.1.6", "23.1.8"))):
                with open(cc, "w") as f:
                    f.write("#!/bin/sh\n[ \"$1\" = -dM ] && cat <<'EOF'\n"
                            "#define __clang__ 1\n#define __GNUC__ 4\n"
                            "#define __clang_major__ 23\n"
                            "#define __clang_minor__ 1\n"
                            f"#define __clang_patchlevel__ {patch}\nEOF\n"
                            "for a; do [ \"$p\" = -o ] && "
                            f"echo {patch} > \"$a\"; p=$a; done\nexit 0\n")
                os.chmod(cc, 0o755)
                compiler_version.cache_clear()
                got = stale_version(d, {"CMAKE_CXX_COMPILER": cc})
                if got != stale:
                    errs.append(f"stale_version: {got}, not {stale}")
                saved, err = check, io.StringIO()
                globals()["check"] = lambda cmd: print(cmd[0], file=err)
                try:
                    with contextlib.redirect_stderr(err):
                        cmake_build(d, d, {"CMAKE_CXX_COMPILER": cc}, [])
                except SystemExit:
                    pass
                globals()["check"] = saved
                want(err.getvalue(), "which is 23.1.8 now" if stale
                     else "ninja")
                with open(build_native(os.path.join(d, "n"), cc,
                                       "fib")) as f:
                    if f.read() != f"{patch}\n":
                        errs.append("build_native: kept another version's")
        # A tree keeps its sources: another --against, or checkout, is
        # refused, the same one by another spelling is not.
        src = os.path.join(d, "master")
        os.mkdir(src)
        cache["CMAKE_HOME_DIRECTORY"] = src
        if stale_source(cache, os.path.join(d, ".", "master")):
            errs.append("stale_source: refused its own sources")
        if stale_source(cache, d) != src:
            errs.append("stale_source: took other sources")
        if not stale_source({}, src):
            errs.append("stale_source: took a cache without sources")
    # check_core stops when ssh can't reach the host, or a command fails
    # there, rather than call it idle, and send_remote takes no path to
    # delete.
    if os.name == "posix":
        global REMOTE, SSHCTL
        saved = REMOTE, SSHCTL, os.environ["PATH"]
        with tempfile.TemporaryDirectory() as d:
            for name in ("ssh", "scp"):
                with open(os.path.join(d, name), "w") as f:
                    f.write(f"#!/bin/sh\necho '{name}: no route'\nexit 255\n")
                os.chmod(os.path.join(d, name), 0o755)
            os.environ["PATH"] = d + os.pathsep + os.environ["PATH"]
            for rdir, part in (("swashm-bench", "what runs on h: ssh: no"),
                               ("", "expected a name"),
                               ("/", "expected a name"),
                               ("../x", "expected a name"),
                               ("a b", "expected a name")):
                REMOTE, SSHCTL = ("h", 2, rdir), "s"
                err = io.StringIO()
                try:
                    with contextlib.redirect_stderr(err):
                        send_remote("x.tar", "")
                except SystemExit:
                    want(err.getvalue(), part)
                else:
                    errs.append(f"send_remote: took {rdir!r}")
            tl = '"tasklist.exe","9","Services","0","9,000 K"'
            for tasks, pins, part in (
                    (tl, "x 7 16\nlisted", "idle"),
                    (tl, "x 7 4\nlisted", "2 or 3 is taken: x 7;"),
                    (tl, "x 7 8\nlisted", "2 or 3 is taken: x 7;"),
                    ("ERROR: Access denied", "listed", "h: ERROR: Access"),
                    (tl, "'powershell' is not known", "h: 'powershell' is"),
                    (tl, "x 7 16", "h: x 7 16"), (tl, "", "h: no answer")):
                with open(os.path.join(d, "ssh"), "w") as f:
                    f.write(f"#!/bin/sh\ncase $* in\n*tasklist*) cat <<'EOF'\n"
                            f"{tasks}\nEOF\n;;\n*) cat <<'EOF'\n{pins}\n"
                            f"EOF\nesac\nexit 1\n")
                REMOTE, err, got = ("h", 2, "d"), io.StringIO(), "idle"
                try:
                    with contextlib.redirect_stderr(err), \
                            contextlib.redirect_stdout(io.StringIO()):
                        check_core()
                except SystemExit:
                    got = err.getvalue()
                want(got, part)
            # vshare.py's ssh socket is sshctl's too, not in its own
            # --build-dir, whose path may be too long for one.
            args = os.path.join(d, "args")
            open(args, "w").close()
            with open(os.path.join(d, "ssh"), "w") as f:
                f.write(f"#!/bin/sh\necho \"$@\" >> '{args}'\nexit 255\n")
            subprocess.run([sys.executable, os.path.join(HERE, "vshare.py"),
                            "--host", "h", "--build-dir",
                            os.path.join(d, "b" * 90),
                            os.path.join(KDIR, "fib.wasm")],
                           stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL)
            with open(args) as f:
                ctl = re.search(r"ControlPath=(\S+)", f.read())
            if not ctl:
                errs.append("vshare.py --host: no ssh with a ControlPath")
            elif len(ctl[1]) - 2 + 40 + 17 >= 104:
                errs.append(f"vshare.py: {ctl[1]!r} too long for a socket")
        REMOTE, SSHCTL, os.environ["PATH"] = saved
    # --host's ssh socket stays under macOS's 104 bytes whatever
    # --build-dir is: %C expands to 40 hex digits, and ssh first
    # listens on the path plus 17 bytes.
    if os.name == "posix":
        ctl = sshctl()
        if "%C" not in ctl or len(ctl) - 2 + 40 + 17 >= 104:
            errs.append(f"sshctl: {ctl!r} too long for a socket")
    # Every kernel has a kernels.txt row, so a CTest (bench/<kernel>)
    # checks its smoke checksum, and every committed .wasm is a kernel.
    rows = read_kernels()
    for k, n, sn in KERNELS:
        if k not in rows:
            errs.append(f"{k}: no kernels.txt row, so no CTest runs it")
        elif rows[k][0] != n or rows[k][2] != sn:
            errs.append(f"{k}: kernels.txt's n {rows[k][0]}, {rows[k][2]} "
                        f"differ from KERNELS' {n}, {sn}")
    known = {k for k, _, _ in KERNELS}
    for k in sorted(set(rows) - known):
        errs.append(f"{k}: a kernels.txt row, not in KERNELS")
    for f in sorted(os.listdir(KDIR)):
        if f.endswith(".wasm") and f[:-5] not in known:
            errs.append(f"kernels/{f}: not in KERNELS")
    # --cost master leaves out a 3.0 kernel master's build skips (77),
    # and asks no 2.0 kernel.
    if os.name == "posix":
        fake = ("import sys\n"
                "sys.exit(77 if 'throw' in sys.argv[1] else 0)\n")
        run = lambda k, n: [sys.executable, "-c", fake, k, str(n)]
        tab = {k: (n, 0, sn, 0) for k, n, sn in KERNELS}
        got = predates(run, ["fib", "tailcall", "throw"], tab)
        if got != ["throw"]:
            errs.append(f"predates: {got!r}, expected ['throw']")
        if predates(run, ["fib", "tailcall"], tab):
            errs.append("predates: left out a kernel master runs")
        if predates(lambda k, n: [sys.executable, "-c", "exit(77)"],
                    ["fib", "sieve"], tab):
            errs.append("predates: asked a 2.0 kernel")
        # A GC kernel's LIMIT load (M11's contract without the heap),
        # but not another failure, nor a twin's
        fake = ("import sys\n"
                "if sys.argv[1].startswith('gc_'):\n"
                f"    print({LIMITLOAD!r} + ' at offset 0: x')\n"
                "    sys.exit(1)\n")
        run = lambda k, n: [sys.executable, "-c", fake, k, str(n)]
        got = predates(run, ["fib", "gc_tree", "gc_tree_lin"], tab)
        if got != ["gc_tree"]:
            errs.append(f"predates: {got!r}, expected ['gc_tree']")
        run = lambda k, n: [sys.executable, "-c", "exit(1)", k, str(n)]
        if predates(run, ["gc_tree"], tab):
            errs.append("predates: left out a failed GC kernel")
    # Every kernel outside the G-perf set has a mark, which both cost
    # footers and a comparison note explain.
    with open(os.path.join(HERE, "run.py"), encoding="utf-8") as fh:
        src = fh.read()
    for k in [k for k, _, _ in KERNELS if not in_gset(k)]:
        m = label(k)[len(k):]
        if not m:
            errs.append(f"{k}: outside the G-perf set, unmarked")
        for foot in (cost_footer(gperf()), cost_footer(gperf()[:1])):
            if m not in foot.replace(",", " ").split():
                errs.append(f"{k}: the cost footer lacks {m!r}: {foot!r}")
        if f'"# {m} ' not in src:
            errs.append(f"{k}: no comparison note on {m!r}")
    # The header names swashm_bench_pending only while it lists a
    # kernel, since a pending kernel skips its CTest.
    with open(os.path.join(HERE, "CMakeLists.txt"), encoding="utf-8") as fh:
        pend = re.search(r"^\s*set\(swashm_bench_pending\b([^)]*)\)",
                         fh.read(), re.M)
    head = src[:src.index("\nimport ")]
    if pend is None:
        errs.append("bench/CMakeLists.txt: no swashm_bench_pending")
    elif not pend[1].split() and "swashm_bench_pending" in head:
        errs.append("run.py's header names swashm_bench_pending, empty")
    # baseline.md's last "swashm at" section, the latest gate's, has a
    # row for every kernel.
    with open(os.path.join(HERE, "baseline.md"), encoding="utf-8") as fh:
        last = fh.read().split("\n## swashm at ")[-1]
    for k in [k for k, _, _ in KERNELS if by_default(k)]:
        if not re.search(rf"^\| {re.escape(label(k))} ", last, re.M):
            errs.append(f"baseline.md: the last \"swashm at\" section has "
                        f"no {k} row")
    # The house style's 80 columns, in bench's own sources (the kernels
    # are IN §4.14's).
    for f in ("swashm-bench.cpp", "bigwasm.cpp", "vshare.cpp", "wasm3host.c",
              "wintime.c", "run.py", "vshare.py"):
        with open(os.path.join(HERE, f), encoding="utf-8") as fh:
            for i, line in enumerate(fh, 1):
                if len(line.rstrip("\n")) > 80:
                    errs.append(f"bench/{f}:{i}: over 80 columns")
    for e in errs:
        print(f"run.py: self-test: {e}", file=sys.stderr)
    print(f"run.py: self-test: {'FAIL' if errs else 'PASS'}")
    return 1 if errs else 0


def parser():
    p = argparse.ArgumentParser(description="swashm against wasm3")
    p.add_argument("kernels", nargs="*")
    p.add_argument("--build-kernels", action="store_true")
    p.add_argument("--reps", type=int, default=5)
    p.add_argument("--cc", default=default_compiler("clang", "cc"))
    p.add_argument("--cxx", default=default_compiler("clang++", "c++"))
    p.add_argument("--wasm-cc")
    p.add_argument("--wasm3-cc")
    p.add_argument("--wasm3-src", default=os.path.expanduser("~/src/wasm3"))
    p.add_argument("--build-dir", default=os.path.join(ROOT, "build",
                                                       "bench"))
    p.add_argument("--swashm")
    p.add_argument("--swashm-args", default="")
    p.add_argument("--loads", type=int, default=1)
    p.add_argument("--wasm3")
    p.add_argument("--only", choices=["swashm", "wasm3", "native"])
    p.add_argument("--nice", type=int, default=0)
    p.add_argument("--markdown", action="store_true")
    p.add_argument("--target", choices=sorted(TARGETS), default="M2")
    p.add_argument("--cost", choices=sorted(COSTS))
    p.add_argument("--load", action="store_true")
    p.add_argument("--gc", action="store_true")
    p.add_argument("--gcyoung", type=int, default=0)
    p.add_argument("--host")
    p.add_argument("--pin", type=int, default=2)
    p.add_argument("--remote-dir", default="swashm-bench")
    p.add_argument("--against")
    p.add_argument("--sessions", nargs="+")
    return p


# The options that each mode reads, by their names in args. --host adds
# --pin and --remote-dir, and builds with the host's own gcc and g++.
READS = {
    "--sessions":      "sessions",
    "--build-kernels": "build_kernels kernels cc wasm_cc build_dir nice",
    "--cost":          "cost kernels reps cxx build_dir swashm_args loads "
                       "nice markdown against host",
    "--gc":            "gc kernels reps cxx build_dir swashm swashm_args "
                       "loads nice against gcyoung host",
    "--load":          "load reps cxx build_dir swashm swashm_args nice "
                       "markdown host",
    "the comparison":  "kernels reps cc cxx wasm3_cc wasm3_src build_dir "
                       "swashm swashm_args loads wasm3 only nice markdown "
                       "target host",
}
# Those of the comparison that only some engines' runs read, for --only.
# --target judges swashm against wasm3, so it needs both.
ARMS = {
    "native": {"cc"},
    "wasm3":  {"cc", "wasm3", "wasm3_cc", "wasm3_src"},
    "swashm": {"cxx", "swashm", "swashm_args", "loads"},
}


def misuse(args):
    """What is wrong with these options, or None. One that the mode, or
    the engine that --only names, doesn't read is an error, since its
    user expects it to count."""
    default = vars(parser().parse_args([]))
    given = {k for k, v in vars(args).items() if v != default[k]}
    modes = [m for m in READS if m[2:].replace("-", "_") in given]
    if len(modes) > 1:
        return f"{' and '.join(modes)} are separate modes"
    if args.cost == "master" and not args.against:
        return "--cost master needs --against DIR"
    if args.against and args.cost != "master" and not args.gc:
        return "--against DIR goes with --cost master or --gc"
    if args.swashm and (args.cost or args.against):
        return (f"--swashm: {'--cost' if args.cost else '--against'} builds "
                f"both of its arms")
    what = modes[0] if modes else "the comparison"
    reads = set(READS[what].split())
    if args.only and not modes:
        what = f"--only {args.only}"
        reads -= {"target"}.union(*ARMS.values()) - ARMS[args.only]
    if args.host and "host" in reads:
        what += " with --host"
        reads -= {"cc", "cxx", "swashm", "wasm3", "wasm3_cc"}
        reads |= {"pin", "remote_dir"}
        if args.load:
            reads.add("cxx")            # its modules are made here
        elif not modes:
            reads.add("wasm3_src")      # staged whatever --only says
    elif given & {"pin", "remote_dir"}:
        return "--pin and --remote-dir go with --host"
    extra = sorted(given - reads)
    if extra:
        return (f"{what} takes no " + ("kernels" if extra[0] == "kernels"
                                       else f"--{extra[0].replace('_', '-')}"))
    if args.gcyoung < 0:
        return "--gcyoung: expected 0 or more bytes"
    if args.reps < 1:
        return "--reps: expected 1 or more"
    if not 0 <= args.loads <= 10000:
        return "--loads: expected 0 to 10000"
    return None


def main():
    global REMOTE, SSHCTL
    if sys.argv[1:] == ["--self-test"]:
        return selftest()
    args = parser().parse_args()
    if misuse(args):
        die(misuse(args))
    if args.sessions:
        return combine(args)
    if args.against:
        args.against = os.path.abspath(args.against)
        if not os.path.exists(os.path.join(args.against, "src",
                                           "swashm.cpp")):
            die(f"--against {args.against}: no src/swashm.cpp")
    args.build_dir = os.path.abspath(args.build_dir)
    if args.nice:
        os.nice(args.nice)
    known = {k for k, _, _ in KERNELS}
    for k in args.kernels:
        if k not in known:
            die(f"unknown kernel: {k}")
    if args.build_kernels:
        build_kernels(args, args.kernels)
        return 0
    if args.host:
        os.makedirs(args.build_dir, exist_ok=True)
        SSHCTL = sshctl()
        REMOTE = (args.host, args.pin, args.remote_dir)
    if args.load:
        return load(args)

    table = read_kernels()
    if args.gc:
        if any(k not in GC_KERNELS for k in args.kernels):
            die("--gc times GC kernels (their twins with them)")
        names = args.kernels or [k for k, _, _ in KERNELS
                                 if k in GC_KERNELS]
    else:
        names = args.kernels or [k for k, _, _ in KERNELS
                                 if k in table and by_default(k)]
    for k in names + [k + "_lin" for k in names if args.gc]:
        if k not in table:
            die(f"{k} is not in kernels.txt: run --build-kernels {k}")
    if args.gc:
        return gccompare(args, names, table)
    if args.cost:
        return cost(args, names, table)

    engines = [args.only] if args.only else ["native", "wasm3", "swashm"]
    cmds = {}
    if REMOTE:
        stage_remote(args)
        cmds["swashm"] = lambda k, n: ["swashm-bench.exe", *loadargs(args),
                                       *args.swashm_args.split(),
                                       f"bench/kernels/{k}.wasm", str(n)]
        cmds["wasm3"] = lambda k, n: (
            ["wasm3host.exe"] if k in HOST_KERNELS
            else ["wasm3.exe", "--func", "run"]) + [
                f"bench/kernels/{k}.wasm", str(n)]
        cmds["native"] = lambda k, n: [f"native-{native_of(k)}.exe",
                                       str(n)]
        cmds = {e: cmds[e] for e in engines}
        return compare(args, cmds, names, table)

    if "swashm" in engines:
        exe = args.swashm or build_swashm(
            os.path.join(args.build_dir, "swashm"), args.cxx)
        cmds["swashm"] = lambda k, n: ([exe] + loadargs(args) +
                                       args.swashm_args.split() +
                                       [os.path.join(KDIR, f"{k}.wasm"),
                                        str(n)])
    if "wasm3" in engines:
        cc3 = args.wasm3_cc or args.cc
        b3 = os.path.join(args.build_dir, "wasm3")
        exe3 = args.wasm3 or build_wasm3(b3, cc3, args.wasm3_src)
        host3 = None
        if any(k in HOST_KERNELS for k in names):
            if args.wasm3:
                die("--wasm3 cannot run hostcall: leave it out or name "
                    "the kernels")
            host3 = build_wasm3host(b3, cc3, args.wasm3_src)
        cmds["wasm3"] = lambda k, n: (
            [host3] if k in HOST_KERNELS
            else [exe3, "--func", "run"]) + [os.path.join(KDIR, f"{k}.wasm"),
                                             str(n)]
    if "native" in engines:
        nat = os.path.join(args.build_dir, "native")
        cmds["native"] = lambda k, n: [build_native(nat, args.cc, k),
                                       str(n)]
    return compare(args, cmds, names, table)


if __name__ == "__main__":
    sys.exit(main())
