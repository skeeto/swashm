# bench/vshare.py: the verifier's share of load time (design §6.13)
#
#   uv run --no-project python bench/vshare.py [options] [FILE.wasm...]
#
# Builds bench/vshare.cpp twice with clang -O2: on the sources as they
# are ("with"), and on a copy of src/ whose xfinish skips verify
# ("without"). Then times swashm_load on each module in both, alternating
# the two binaries --rounds times and keeping each one's best, and prints
#
#   share = (with - without) / with
#
# per module, with the module's size and IR cells and the verifier's cost
# per cell. With no files it times the default set: the largest spec2
# suite modules, every bench kernel, and the synthetic big.wasm and
# bigfn.wasm, generated (wat2wasm, wabt) into the build directory.
#
#   --cxx CXX         the compiler (Homebrew clang when present, else c++)
#   --build-dir DIR   scratch directory for binaries and generated
#                     modules (build/vshare)
#   --spec DIR        wast2json output with the spec2 modules
#                     (build/clang-release/tests/spec2)
#   --rounds N        alternations of the two binaries (3)
#   --reps N          rounds of loads per binary run, best kept (7)
#   --target PCT      the share to judge against (25)
#   --all             every module in --spec that loads, not just the
#                     largest; modules without code don't count, and
#                     those under a microsecond are noisy
#   --markdown        print a Markdown table
#
# Exit status: 0 when every module is at or under the target, 1 if one
# is over, 2 on a build or load failure.
#
# Owner: M2 verify (the M5 gate reruns it).
#
# This is free and unencumbered software released into the public domain.
import argparse
import os
import random
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = ("    if (!verify(x->m, c, *x->scratch)) {",
        "    if (0) {")
SPEC = ["br_table.0", "skip-stack-guard-page.0", "names.2", "left-to-right.0",
        "float_literals.0", "memory_copy.96", "nop.0", "call.0", "br.0",
        "call_indirect.0", "if.0", "loop.0", "br_if.0", "func.0",
        "float_exprs.64", "unwind.0", "block.0", "local_tee.0", "return.0",
        "unreachable.0", "select.0", "global.0", "load.0", "memory_grow.4",
        "align.106", "conversions.0", "labels.0", "address.2"]


def gen(path, nfuncs, stmts):
    """A synthetic 2.0 module: nfuncs functions of mixed straight-line
    code, branches and calls, stmts statements each (seeded, so fixed)."""
    rng = random.Random(1)
    out = ['(module (memory 1) (global $g (mut i32) (i32.const 0))']
    for f in range(nfuncs):
        out.append(f'(func $f{f} (export "f{f}") (param $a i32) (param $b i32)'
                   ' (result i32) (local $x i32) (local $y i64) (local $z f64)')
        for _ in range(stmts):
            r = rng.randrange(8)
            out.append([
                '(local.set $x (i32.add (local.get $a) (i32.mul (local.get $b)'
                ' (i32.const 7))))',
                '(local.set $y (i64.xor (local.get $y) (i64.extend_i32_u'
                ' (local.get $x))))',
                '(i32.store offset=8 (i32.and (local.get $x) (i32.const 1023))'
                ' (local.get $b))',
                '(local.set $b (i32.load (i32.and (local.get $a)'
                ' (i32.const 1020))))',
                '(if (i32.lt_s (local.get $x) (local.get $b)) (then (local.set'
                ' $a (i32.sub (local.get $a) (i32.const 1)))) (else (local.set'
                ' $b (i32.shl (local.get $b) (i32.const 1)))))',
                '(local.set $z (f64.add (local.get $z) (f64.convert_i32_s'
                ' (local.get $a))))',
                '(block $l (br_if $l (i32.eqz (local.get $x))) (global.set $g'
                ' (i32.add (global.get $g) (local.get $x))))',
                f'(local.set $a (call $f{f-1} (local.get $b) (local.get $x)))'
                if f else '(nop)',
            ][r])
        out.append('(i32.add (local.get $a) (i32.wrap_i64 (local.get $y))))')
    out.append(')')
    wat = path[:-5] + '.wat'
    with open(wat, 'w') as f:
        f.write('\n'.join(out))
    subprocess.run(['wat2wasm', '-o', path, wat], check=True)


def build(cxx, src, out):
    cmd = [cxx, '-std=c++20', '-O2', '-fno-exceptions', '-fno-rtti',
           '-fno-threadsafe-statics', '-ffp-contract=off', '-fno-math-errno',
           '-w', '-I', src, '-o', out, os.path.join(ROOT, 'bench/vshare.cpp')]
    subprocess.run(cmd, check=True)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('files', nargs='*')
    llvm = '/opt/homebrew/opt/llvm/bin/clang++'
    p.add_argument('--cxx', default=llvm if os.path.exists(llvm) else 'c++')
    p.add_argument('--build-dir', default=os.path.join(ROOT, 'build/vshare'))
    p.add_argument('--spec', default=os.path.join(
        ROOT, 'build/clang-release/tests/spec2'))
    p.add_argument('--rounds', type=int, default=3)
    p.add_argument('--reps', type=int, default=7)
    p.add_argument('--target', type=float, default=25)
    p.add_argument('--all', action='store_true')
    p.add_argument('--markdown', action='store_true')
    a = p.parse_args()

    bd = os.path.abspath(a.build_dir)
    os.makedirs(bd, exist_ok=True)
    nov = os.path.join(bd, 'nov')
    shutil.rmtree(nov, ignore_errors=True)
    os.makedirs(nov)
    shutil.copytree(os.path.join(ROOT, 'src'), os.path.join(nov, 'src'))
    for h in ('swashm.h', 'swashm_test.h'):
        shutil.copy(os.path.join(ROOT, h), nov)
    xlat = os.path.join(nov, 'src/xlat.cpp')
    text = open(xlat).read()
    if text.count(SKIP[0]) != 1:
        sys.exit('vshare.py: cannot find the verify call in xfinish')
    open(xlat, 'w').write(text.replace(SKIP[0], SKIP[1]))
    try:
        build(a.cxx, ROOT, os.path.join(bd, 'with'))
        build(a.cxx, nov, os.path.join(bd, 'without'))
    except subprocess.CalledProcessError:
        return 2

    files = a.files
    if not files:
        files = [os.path.join(a.spec, s + '.wasm') for s in SPEC]
        if a.all:
            files = sorted(os.path.join(a.spec, s) for s in os.listdir(a.spec)
                           if s.endswith('.wasm'))
        files = [f for f in files if os.path.exists(f)]
        kd = os.path.join(ROOT, 'bench/kernels')
        files += sorted(os.path.join(kd, k) for k in os.listdir(kd)
                        if k.endswith('.wasm'))
        for name, nf, ns in (('big', 3000, 40), ('bigfn', 1, 30000)):
            path = os.path.join(bd, name + '.wasm')
            if not os.path.exists(path):
                gen(path, nf, ns)
            files.append(path)

    best = {}
    for _ in range(a.rounds):
        for v in ('with', 'without'):
            r = subprocess.run([os.path.join(bd, v), str(a.reps)] + files,
                               capture_output=True, text=True)
            if r.returncode:
                sys.stderr.write(r.stderr)
                return 2
            if v == 'with' and not a.all:
                sys.stderr.write(r.stderr)
            for line in r.stdout.splitlines():
                path, size, cells, us = line.rsplit(' ', 3)
                k = (v, path)
                best[k] = min(best.get(k, 1e18), float(us))
                best[('info', path)] = (int(size), int(cells))

    over = 0
    if a.markdown:
        print('| module | bytes | cells | load us | without | share |'
              ' ns/cell |')
        print('|---|---:|---:|---:|---:|---:|---:|')
    files = [f for f in files if ('with', f) in best and ('without', f) in best]
    for f in files:
        w, wo = best[('with', f)], best[('without', f)]
        size, cells = best[('info', f)]
        share = 100 * (w - wo) / w if w > 0 else 0
        ns = 1000 * (w - wo) / cells if cells else 0
        over += cells > 0 and share > a.target   # no code, no verify
        name = os.path.basename(f)
        if a.markdown:
            print(f'| {name} | {size} | {cells} | {w:.1f} | {wo:.1f} |'
                  f' {share:.1f}% | {ns:.1f} |')
        else:
            print(f'{name:28} {size:8} {cells:7} {w:10.1f} {wo:10.1f}'
                  f' {share:5.1f}% {ns:5.1f} ns/cell')
    print(f'verdict: {"FAIL" if over else "PASS"}, {over} of {len(files)}'
          f' over {a.target:g}%')
    return 1 if over else 0


if __name__ == '__main__':
    sys.exit(main())
