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
# suite modules, every bench kernel, the synthetic big.wasm and
# bigfn.wasm, generated (wat2wasm, wabt) into the build directory, and
# smithbig.wasm, design §10.1's "big" (bench/bigwasm.cpp: 20,000 smith
# functions, 10 MB, as run.py --load and CTest bench/big make it).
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
#                     those under a microsecond are noisy. Without it,
#                     every module named or in the default set must load
#   --markdown        print a Markdown table
#   --host HOST       time on HOST, a Windows machine with w64devkit (as
#                     run.py --host): copies both source trees, vshare.cpp,
#                     wintime.c and the modules (made here) there by scp,
#                     builds "with" and "without" with g++ -O2, and runs
#                     each pinned to --pin by wintime, after run.py's
#                     check that no other pinned process holds that core
#   --pin CPU         the logical processor for --host (2)
#   --remote-dir D    the staging directory under the host's %TMP%
#                     (vshare)
#
# Exit status: 0 when every module is at or under the target, 1 if one
# is over, 2 on a build or load failure: a module that does not load
# (outside --all), one that loads in only one of the two builds (even
# with --all), or a module of the default set missing from --spec.
#
# Owner: M2 verify (the M5 gate reruns it); smithbig.wasm, M5 bench.
#
# This is free and unencumbered software released into the public domain.
import argparse
import os
import random
import re
import shutil
import subprocess
import sys
import tarfile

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


LINE = re.compile(r'^(\S+) (\d+) (\d+) ([\d.]+)\r?$')


def remote(a, bd, nov, files):
    """--host: stage, build, and return a function that runs one binary
    pinned there on every file, giving its output with local paths."""
    sys.path.insert(0, os.path.join(ROOT, 'bench'))
    sys.dont_write_bytecode = True   # no bench/__pycache__
    import run as rp
    rp.SSHCTL = os.path.join(bd, 'ssh-%h')
    rp.REMOTE = (a.host, a.pin, a.remote_dir)
    names = {f'm/{i}-{os.path.basename(f)}': f for i, f in enumerate(files)}
    tarpath = os.path.join(bd, a.remote_dir + '.tar')
    with tarfile.open(tarpath, 'w') as t:
        t.add(os.path.join(ROOT, 'src'), 'src', filter=rp.keep)
        t.add(os.path.join(nov, 'src'), 'nov/src', filter=rp.keep)
        for h in ('swashm.h', 'swashm_test.h'):
            t.add(os.path.join(ROOT, h), h)
            t.add(os.path.join(nov, h), 'nov/' + h)
        for f in ('vshare.cpp', 'wintime.c'):
            t.add(os.path.join(ROOT, 'bench', f), 'bench/' + f)
        for n, f in names.items():
            t.add(f, n)
    fl = ('-std=c++20 -O2 -fno-exceptions -fno-rtti -fno-threadsafe-statics'
          ' -ffp-contract=off -fno-math-errno -w')
    rp.send_remote(tarpath, f"""g++ {fl} -I . -o with.exe bench/vshare.cpp
g++ {fl} -I nov -o without.exe bench/vshare.cpp
echo "remote: with.exe, without.exe: g++ {fl}"
""")
    load = os.getloadavg()
    print(f'# host {a.host}, pinned to logical processor {a.pin}; local load'
          f' average {load[0]:.2f}')
    rp.check_core()

    def runv(v, reps):
        out, err, bad = [], [], 0
        chunk = list(names)
        # cmd.exe takes about 8,000 characters per line.
        for i in range(0, len(chunk), 100):
            _, status, text = rp.run_remote([v + '.exe', str(reps)] +
                                            chunk[i:i+100])
            bad |= status
            for line in text.splitlines():
                m = LINE.match(line)
                if m and m.group(1) in names:
                    out.append(' '.join((names[m.group(1)],) + m.groups()[1:]))
                elif line.strip() and not line.startswith('wintime:'):
                    err.append(line.rstrip('\r') + '\n')
        return bad, '\n'.join(out), ''.join(err)
    return runv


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
    p.add_argument('--host')
    p.add_argument('--pin', type=int, default=2)
    p.add_argument('--remote-dir', default='vshare')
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
    if not a.host:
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
        missing = [f for f in files if not os.path.exists(f)]
        if missing and not a.all:
            names = ', '.join(os.path.basename(f) for f in missing)
            print(f'vshare.py: {len(missing)} of the {len(SPEC)} spec2'
                  f' modules are not in {a.spec}: {names}; build the spec2'
                  ' suite or pass --spec', file=sys.stderr)
            return 2
        kd = os.path.join(ROOT, 'bench/kernels')
        files += sorted(os.path.join(kd, k) for k in os.listdir(kd)
                        if k.endswith('.wasm'))
        for name, nf, ns in (('big', 3000, 40), ('bigfn', 1, 30000)):
            path = os.path.join(bd, name + '.wasm')
            if not os.path.exists(path):
                gen(path, nf, ns)
            files.append(path)
        bigexe = os.path.join(bd, 'bigwasm')
        path = os.path.join(bd, 'smithbig.wasm')
        subprocess.run([a.cxx, '-std=c++20', '-O2', '-w', '-o', bigexe,
                        os.path.join(ROOT, 'bench/bigwasm.cpp')], check=True)
        subprocess.run([bigexe, '20000', path], check=True)
        files.append(path)

    def runv(v, reps):
        r = subprocess.run([os.path.join(bd, v), str(reps)] + files,
                           capture_output=True, text=True)
        return r.returncode, r.stdout, r.stderr
    if a.host:
        runv = remote(a, bd, nov, files)

    best = {}
    for _ in range(a.rounds):
        for v in ('with', 'without'):
            status, stdout, stderr = runv(v, a.reps)
            # vshare's 1 is a module that did not load, which --all
            # skips; the check after the rounds catches the others.
            if status and (status != 1 or not a.all):
                sys.stderr.write(stderr)
                return 2
            if v == 'with' and not a.all:
                sys.stderr.write(stderr)
            for line in stdout.splitlines():
                path, size, cells, us = line.rsplit(' ', 3)
                k = (v, path)
                best[k] = min(best.get(k, 1e18), float(us))
                best[('info', path)] = (int(size), int(cells))

    if a.host:
        sys.modules['run'].check_core()
    over = 0
    if a.markdown:
        print('| module | bytes | cells | load us | without | share |'
              ' ns/cell |')
        print('|---|---:|---:|---:|---:|---:|---:|')
    bad = 0
    for f in files:
        w, wo = ('with', f) in best, ('without', f) in best
        if w != wo:
            print(f'vshare.py: {f}: loads only {"with" if w else "without"}'
                  ' the verifier', file=sys.stderr)
            bad = 1
        elif not w and not a.all:
            print(f'vshare.py: {f}: did not load', file=sys.stderr)
            bad = 1
    if bad:
        return 2
    files = [f for f in files if ('with', f) in best]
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
