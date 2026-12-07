# bench/run.py: the benchmark harness (design §10.1): swashm against wasm3
#
#   uv run --no-project python bench/run.py [options] [KERNEL...]
#
# Builds swashm-bench (Release, -O2) and wasm3 (out of tree, from the
# read-only ~/src/wasm3, with -Dd_m3GuardedMemory=0 for explicit bounds
# checks, IN §4.14) under build/bench/, plus each kernel natively. Then
# runs every kernel of bench/kernels/kernels.txt (or those named) at its
# benchmark n, takes the best of --reps CPU times (user+sys of the child
# process, so load and process start count for both engines), checks
# every checksum modulo 2^32 against the native one recorded in
# kernels.txt, and prints a table with the swashm / wasm3 and swashm /
# native ratios and geometric means, then the verdict on the M2 target
# (geomean <= 1.5x, no kernel above 2x; --target picks M5's).
#
# SIMD kernels (simd, marked "*" in the table) are built with -msimd128.
# wasm3 has no SIMD, so they run on swashm and natively only: their
# wasm3 cells read "n/a", and they are left out of every geomean and of
# the target, which stay over the kernels wasm3 runs (the G-perf set),
# comparable with baseline.md. Since M3 swashm runs them, and a
# failure on one counts like any other.
#
#   --build-kernels   rebuild bench/kernels/*.wasm and kernels.txt (needs
#                     a wasm32 clang and wasm-ld) instead of timing; with
#                     wabt installed, wasm-validate checks each for 2.0
#                     (without SIMD, or for a SIMD kernel that it does
#                     use SIMD) and wasm-interp checks its smoke checksum
#   --wasm-cc CC      the wasm32 clang (Homebrew clang when present)
#   --reps N          best of N runs per engine and kernel (5)
#   --cc, --cxx       compilers for wasm3 and the natives, and for
#                     swashm (Homebrew clang when present)
#   --wasm3-cc CC     a different compiler for wasm3
#   --build-dir DIR   build tree (build/bench)
#   --swashm PATH     use this swashm-bench instead of building one, e.g.
#                     swashm-bench-test with --swashm-args=--plain
#   --swashm-args S   extra arguments for swashm-bench (--fuel, --slice)
#   --wasm3 PATH      use this wasm3 instead of building one
#   --only ENGINE     time one engine: swashm, wasm3 or native
#   --nice N          raise this process's niceness first (children
#                     inherit it); lowering it needs root
#   --markdown        print the table as Markdown
#   --target M2|M5    which §10.2 target to judge (M2)
#
# Exit status: 0 when every run succeeded with the right checksum, else
# 1 (the verdict on the target is printed, not part of the status).
#
# macOS cannot pin a process to a core, so results need an idle machine
# (§10.1); the best of N filters out most interference from processes at
# lower priority, such as a background fuzz campaign, and the header
# prints the load average so a noisy run shows. Linux: run under taskset.
#
# This is free and unencumbered software released into the public domain.
import argparse
import math
import os
import re
import resource
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
KDIR = os.path.join(HERE, "kernels")

# Kernel, benchmark n (0.08-1.4 s under wasm3 on the M4, IN §1.13), and
# smoke n (milliseconds, for the bench/<kernel> CTests). simd, which
# wasm3 cannot run, is sized by its native time instead, 0.04 s, inside
# the others' native range (0.02-0.2 s). wabt's wasm-interp takes 24 s
# on it, against about 37 s on nbody, so an interpreter's time should
# land in the others' range too.
KERNELS = [
    ("fib",      35,      20),
    ("sieve",    30,      1),
    ("matmul",   20,      2),
    ("crc32",    400,     2),
    ("sha256",   1000,    4),
    ("mandel",   1000,    50),
    ("heapsort", 20,      1),
    ("vm",       30000,   100),
    ("nbody",    3000000, 1000),
    ("memops",   2000000, 10000),
    ("simd",     4000,    4),
]

# Kernels that use SIMD (design §10.1's simd: a -msimd128 dot product and
# blur). wasm3 has no SIMD; see the header.
SIMD_KERNELS = {"simd"}

# Wasm 2.0 without SIMD: the MVP plus exactly 2.0's other features
# (SIMD_KERNELS add -msimd128, never -mrelaxed-simd). No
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
TARGETS = {"M2": (1.5, 2.0), "M5": (1.0, 1.25)}


def die(msg):
    print(f"run.py: {msg}", file=sys.stderr)
    sys.exit(2)


def default_compiler(name, fallback):
    path = f"/opt/homebrew/opt/llvm/bin/{name}"
    return path if os.access(path, os.X_OK) else fallback


def check(cmd):
    """Run cmd quietly; on failure show its output and exit."""
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       stdin=subprocess.DEVNULL)
    if r.returncode:
        sys.stderr.write(r.stdout.decode(errors="replace"))
        die(f"failed ({r.returncode}): {' '.join(cmd)}")


def cmake_build(src, build, defs, targets):
    if not os.path.exists(os.path.join(build, "build.ninja")):
        check(["cmake", "-G", "Ninja", "-S", src, "-B", build] +
              [f"-D{k}={v}" for k, v in defs.items()])
    check(["ninja", "-C", build] + targets)


def build_wasm3(build, cc):
    src = os.path.expanduser("~/src/wasm3")
    if not os.path.isdir(src):
        die(f"{src} not found: pass --wasm3 or --only")
    cmake_build(src, build, {
        "CMAKE_BUILD_TYPE": "Release",
        "CMAKE_C_COMPILER": cc,
        "CMAKE_C_FLAGS": "-Dd_m3GuardedMemory=0",
        "BUILD_WASI": "simple",
    }, [])
    return os.path.join(build, "wasm3")


def build_swashm(build, cxx):
    cmake_build(ROOT, build, {
        "CMAKE_BUILD_TYPE": "Release",
        "CMAKE_CXX_COMPILER": cxx,
        "SWASHM_BENCH": "ON",
        "SWASHM_TESTS": "OFF",
        "SWASHM_TOOLS": "OFF",
    }, ["swashm-bench"])
    return os.path.join(build, "bench", "swashm-bench")


def is_simd(kernel):
    return kernel in SIMD_KERNELS


def label(kernel):
    return kernel + "*" if is_simd(kernel) else kernel


def build_native(build, cc, kernel):
    os.makedirs(build, exist_ok=True)
    src = os.path.join(KDIR, f"{kernel}.c")
    exe = os.path.join(build, kernel)
    deps = [src, os.path.join(KDIR, "common.h"),
            os.path.join(KDIR, "native.c")]
    if (not os.path.exists(exe) or
            os.path.getmtime(exe) < max(map(os.path.getmtime, deps))):
        check([cc, "-O2", "-ffp-contract=off", f'-DKERNEL="{src}"', "-o",
               exe, os.path.join(KDIR, "native.c")])
    return exe


def run_cpu(cmd):
    """Run cmd; return (CPU seconds of the child, status, output)."""
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       stdin=subprocess.DEVNULL)
    after = resource.getrusage(resource.RUSAGE_CHILDREN)
    cpu = ((after.ru_utime - before.ru_utime) +
           (after.ru_stime - before.ru_stime))
    return cpu, r.returncode, r.stdout.decode(errors="replace")


CHECKSUM = {
    "swashm": re.compile(r"^checksum: (\d+)$", re.M),
    "native": re.compile(r"^checksum: (\d+)$", re.M),
    "wasm3":  re.compile(r"^Result: (-?\d+)$", re.M),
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
    or a wrong checksum. The engines take turns, rep by rep, so that a
    change in the machine's load hits them alike."""
    best = {e: None for e in cmds}
    failed = set()
    for _ in range(reps):
        for e in cmds:
            if e in failed:
                continue
            t, c = one_run(e, cmds[e](k, n))
            if t is None:
                errors.append(f"{k}: {e}: {c}")
            elif c != want:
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
    with open(path) as f:
        for line in f:
            if line[:1].isalpha():
                k, n, c, sn, sc = line.split()
                r[k] = (int(n), int(c), int(sn), int(sc))
    return r


def build_kernels(args):
    wasm_cc = args.wasm_cc or default_compiler("clang", "wasm32-clang")
    validate = shutil.which("wasm-validate")
    interp = shutil.which("wasm-interp")
    lines = []
    for k, n, sn in KERNELS:
        src = os.path.join(KDIR, f"{k}.c")
        out = os.path.join(KDIR, f"{k}.wasm")
        simd = ["-msimd128"] if is_simd(k) else []
        check([wasm_cc] + WASM_FLAGS + simd + ["-o", out, src])
        if validate and not simd:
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
        if interp:
            r = subprocess.run([interp] + WABT_V2 +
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


def main():
    p = argparse.ArgumentParser(description="swashm against wasm3")
    p.add_argument("kernels", nargs="*")
    p.add_argument("--build-kernels", action="store_true")
    p.add_argument("--reps", type=int, default=5)
    p.add_argument("--cc", default=default_compiler("clang", "cc"))
    p.add_argument("--cxx", default=default_compiler("clang++", "c++"))
    p.add_argument("--wasm-cc")
    p.add_argument("--wasm3-cc")
    p.add_argument("--build-dir", default=os.path.join(ROOT, "build",
                                                       "bench"))
    p.add_argument("--swashm")
    p.add_argument("--swashm-args", default="")
    p.add_argument("--wasm3")
    p.add_argument("--only", choices=["swashm", "wasm3", "native"])
    p.add_argument("--nice", type=int, default=0)
    p.add_argument("--markdown", action="store_true")
    p.add_argument("--target", choices=sorted(TARGETS), default="M2")
    args = p.parse_args()

    if args.nice:
        os.nice(args.nice)
    if args.build_kernels:
        build_kernels(args)
        return 0

    table = read_kernels()
    names = args.kernels or [k for k, _, _ in KERNELS]
    for k in names:
        if k not in table:
            die(f"unknown kernel: {k}")

    engines = [args.only] if args.only else ["native", "wasm3", "swashm"]
    cmds = {}
    if "swashm" in engines:
        exe = args.swashm or build_swashm(
            os.path.join(args.build_dir, "swashm"), args.cxx)
        cmds["swashm"] = lambda k, n: ([exe] + args.swashm_args.split() +
                                       [os.path.join(KDIR, f"{k}.wasm"),
                                        str(n)])
    if "wasm3" in engines:
        exe3 = args.wasm3 or build_wasm3(
            os.path.join(args.build_dir, "wasm3"),
            args.wasm3_cc or args.cc)
        cmds["wasm3"] = lambda k, n: [exe3, "--func", "run",
                                      os.path.join(KDIR, f"{k}.wasm"),
                                      str(n)]
    if "native" in engines:
        nat = os.path.join(args.build_dir, "native")
        cmds["native"] = lambda k, n: [build_native(nat, args.cc, k),
                                       str(n)]

    load = os.getloadavg()
    print(f"# best of {args.reps} CPU times (s); load average "
          f"{load[0]:.2f} {load[1]:.2f} {load[2]:.2f}; niceness "
          f"{os.nice(0)}")
    if load[0] > 1.5:
        print("# warning: the machine is busy; other processes compete "
              "for the CPU")

    if args.markdown:
        print("| kernel | n | native | wasm3 | swashm | swashm / wasm3 | "
              "swashm / native |")
        print("|---|---:|---:|---:|---:|---:|---:|")
    else:
        print(f"{'kernel':<9} {'n':>8} {'native':>7} {'wasm3':>7} "
              f"{'swashm':>7} {'sw/w3':>7} {'sw/nat':>7}  checksum")

    def ratio(a, b):
        return a / b if a and b else None

    def rfmt(r):
        return "-" if r is None else f"{r:.2f}x"

    ok = True
    gset = [k for k in names if not is_simd(k)]     # the G-perf set
    times = {e: [] for e in ("native", "wasm3", "swashm")}
    ratios = []
    natratios = []
    errors = []
    for k in names:
        n, want = table[k][0], table[k][1]
        kcmds = {e: c for e, c in cmds.items()
                 if not (e == "wasm3" and is_simd(k))}
        best = measure(kcmds, k, n, want, args.reps, errors)
        row = {}
        cell = {}
        for e in ("native", "wasm3", "swashm"):
            row[e] = best.get(e)
            cell[e] = fmt(row[e])
            if e == "wasm3" and is_simd(k):
                cell[e] = "n/a"
            elif row[e] is not None:
                if not is_simd(k):
                    times[e].append(row[e])
            elif e in kcmds:
                ok = False
        r3 = ratio(row["swashm"], row["wasm3"])
        rn = ratio(row["swashm"], row["native"])
        if not is_simd(k):
            if r3 is not None:
                ratios.append(r3)
            if rn is not None:
                natratios.append(rn)
        rs = "n/a" if is_simd(k) else rfmt(r3)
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

    if len(gset) < len(names):
        print("# * SIMD kernel: wasm3 has no SIMD, so swashm against "
              "native only; not in the\n#   geomeans or the target, "
              "which cover the kernels wasm3 runs")
    for err in errors:
        print(f"run.py: {err}", file=sys.stderr)
    if gr is not None:
        gmax, kmax = TARGETS[args.target]
        worst = max(ratios)
        verdict = "PASS" if gr <= gmax and worst <= kmax else "FAIL"
        print(f"# {args.target} target: geomean <= {gmax}x and no kernel "
              f"above {kmax}x: {verdict} (geomean {gr:.2f}x, worst "
              f"{worst:.2f}x)")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
