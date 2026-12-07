# swashm fuzzing and host ledger

Owner: the fuzz agent (M4), and until then the lead. Design §9.5, §9.6
and §17.

## Campaigns

One line per campaign: target, configuration, CPU hours, executions,
coverage, findings.

| Date | Target | Configuration | CPU h | Executions | Coverage | Findings |
|---|---|---|---|---|---|---|
| 2026-12-06 | fuzz_validdiff | Mac, clang 23 -O1 ASan+UBSan, libFuzzer -fork=6, seeds spec2 .wasm (4,581); runs 1-3 (36 min) triaged the allowlist, run 4 (47 min, -DVALIDDIFF_KNOWN, -use_value_profile=1) clean | 8.3 | 470M | cov 2220, ft 19481, corpus 5738 | 2 swashm category swaps (module.cpp codesection: invalid truncated body; unknown function type hides malformed bodies); 8 wabt deviations allowlisted |
| 2026-12-06 | fuzz_load | M1 gate (58ebb73), Mac, clang 23 -O1 ASan+UBSan, libFuzzer -fork=5, 10 min, seeds spec2 .wasm (4,581) | 0.8 | 9.8M | cov 2130, ft 9068, corpus 3270 | none |
| 2026-12-06 | fuzz_json | M1 gate (58ebb73), as above, seeds spec2 .json (148) | 0.8 | 2.2M | cov 735, ft 4212, corpus 735 | none |
| 2026-12-06 | fuzz_validdiff | M1 gate (58ebb73), as above, seeds spec2 .wasm | 0.8 | 35M | cov 2186, ft 10732, corpus 3870 | none |
| 2026-12-06 | fuzz_load | M1 G-fuzz (M1 sources, build/fuzz-m1: clang 23 Release, libFuzzer, SWASHM_FUZZ_WABT), Mac, nice 19, -timeout=10 -rss_limit_mb=4096; part 1 (5,566 s) ended on spurious timeouts when the lead paused the processes, part 2 resumed the corpus; -fork=7, 5,566 + 6,821 s | 24.1 | 131M | cov 2136, ft 10453, corpus 3658 | none |
| 2026-12-06 | fuzz_json | M1 G-fuzz (M1 sources, build/fuzz-m1: clang 23 Release, libFuzzer, SWASHM_FUZZ_WABT), Mac, nice 19, -timeout=10 -rss_limit_mb=4096; part 1 (5,566 s) ended on spurious timeouts when the lead paused the processes, part 2 resumed the corpus; -fork=4, 5,566 + 16,025 s | 24.0 | 36.5M | cov 753, ft 4845, corpus 760 | none |
| 2026-12-06 | fuzz_validdiff | M1 G-fuzz (M1 sources, build/fuzz-m1: clang 23 Release, libFuzzer, SWASHM_FUZZ_WABT), Mac, nice 19, -timeout=10 -rss_limit_mb=4096; part 1 (5,566 s) ended on spurious timeouts when the lead paused the processes, part 2 resumed the corpus; -fork=4, 5,565 + 14,530 s, then 1,719 s from its corpus on m2 with the skip (clang Debug ASan+UBSan) | 24.2 | 802M | cov 2206, ft 11745, corpus 3922 (part 3: cov 2966 in the M2 binary) | 1 wabt deviation: wabt fails a read at 2^28 locals in a body, the spec allows totals under 2^32; skipped in m2-vdiff (8351b17) with regress inputs local-count-wabt-cap.wasm and local-count-2pow32.wasm |
| 2026-12-06 | fuzz_run, fuzz_resume, fuzz_stack, fuzz_oom, fuzz_chaos | M2 integration (7dc4834), Mac, build/fuzz-m2 (clang 23, SWASHM_FUZZ, ASan+UBSan), 60 s each, one process | 0.02 each | not recorded | not recorded | none |
| 2026-12-06 | fuzz_diff | M2 integration, as above, against wabt (2.0 flags), 60 s | 0.02 | not recorded | not recorded | none |
| 2026-12-06 | fuzz_verify | M2 integration, as above, 60 s, then 120 s after the fix | 0.05 | not recorded | not recorded | 1: ASan use-after-poison in instantiate: the harness reuses one store region and abandoned blocks stayed poisoned; fixed in store.cpp (swashm_newstore unpoisons its region) |
| 2026-12-06 | fuzz_run, fuzz_resume, fuzz_stack, fuzz_oom, fuzz_chaos, fuzz_diff | M2 smith fix (m2-fix-smith-r1), Mac, clang libFuzzer trees with and without wasm3, 120 s each, then 10 min of fuzz_diff with wasm3 | about 0.4 | not recorded | not recorded | 2: the fix's own fuzz_oom setup check (fixed; regress/fuzz_oom/inject-newstore); the xbinary operand-order bug (fuzz_diff, owner xlat: a left i64 constant outside the i32 range kept the mirrored order with the unmirrored op) |
| 2026-12-06 | fuzz_diff | M2 review (7dc4834), Mac, clang Debug, SWASHM_FUZZ_WABT, against wabt, 5 cores: 20 min on m2, then 45 min (2709 s) with the xbinary fix | 5.4 | 778k (fixed build) | cov 4058, corpus 2851 | the xbinary bug again: 181 artifacts, all passing with the fix; none after it |
| 2026-12-06 | fuzz_resume, fuzz_diff, fuzz_run | M2 review (7dc4834), Mac, clang Debug -O1 ASan+UBSan: fuzz_resume 2 x 45 min; fuzz_diff without wabt or wasm3 (plain vs optimized) 45 min; fuzz_run 2 x 33-45 min, then 2 x 15 min with the xbinary fix | 4.9 | resume 323k, diff 145k, run 183k + 40.5k | not recorded | fuzz_run stopped on the xbinary bug in both runs; none after the fix |
| 2026-12-06 | fuzz_verify | M2 review (7dc4834), Mac, clang ASan+UBSan, libFuzzer 5 workers x 3001 s, seeds regress/fuzz_verify and 3,452 spec2 non-SIMD modules | 4.2 | 4.3M | cov 4453, corpus 7100 | none |
| 2026-12-06 | fuzz_run, fuzz_stack, fuzz_oom, fuzz_chaos | M2 review (7dc4834), Mac, clang 23 Debug ASan+UBSan, -fork, about 43 min wall each, 6 workers in all (fuzz_chaos 3), load average 70-85 | 4.3 | run 104k, stack 124k, oom 200k, chaos 867k | cov 1684 / 1668 / 1857 / 3530; corpus 277 / 291 / 431 / 3268 | none |
| 2026-12-06 | fuzz_verify, fuzz_run, fuzz_resume | M2 G-perf (m2-perf), Mac, clang Debug ASan: fuzz_verify 600 s; fuzz_run 4 x 900 s twice; fuzz_resume 600 s | about 2.3 | verify 454k, run about 288k (second round), resume 74k | not recorded | 2, both pre-existing: the xbinary bug (fixed in m2-perf; tests/wast/operands.wast); the twin miscount of nested side-exec reentry (fixed at db82de4, below) |
| 2026-12-06 | fuzz_verify | M2 verifier speed (m2-vspeed), Mac, clang ASan+UBSan, 4 workers x 1501 s, seeds regress/fuzz_verify and spec2 | 1.7 | 1.9M | not recorded | none |
| 2026-12-06 | fuzz_load | M2 gate smoke (e7bed14), Mac, build/fuzz (clang 23, SWASHM_FUZZ, wabt, ASan+UBSan), libFuzzer -fork=3, 300 s, nice 5, seeds regress and spec2 | 0.25 | 3.6M | cov 2868, ft 12123, corpus 3048 | none |
| 2026-12-06 | fuzz_json | M2 gate smoke (e7bed14), as above | 0.25 | 1.6M | cov 753, ft 4208, corpus 680 | none |
| 2026-12-06 | fuzz_validdiff | M2 gate smoke (e7bed14), as above, against wabt | 0.25 | 17.3M | cov 2960, ft 14645, corpus 3823 | none |
| 2026-12-06 | fuzz_verify | M2 gate smoke (e7bed14), as above | 0.25 | 706k | cov 4950, ft 24064, corpus 6724 | none |
| 2026-12-06 | fuzz_run | M2 gate smoke (e7bed14), as above; stopped on its finding | under 0.1 | 731 | cov 3673, ft 15255, corpus 487 | 1, a harness bug: "twin counted 6207, fuel consumed 6218", nested reentry on the side exec counted twice; fixed in db82de4 (Host.sidedepth), regress/fuzz_run |
| 2026-12-06 | fuzz_stack | M2 gate smoke (e7bed14), as above; stopped on its finding | under 0.1 | 13 | cov 2802, ft 6234 | 1, a harness bug: "unbounded recursion completed", a generated prologue argument branched out before the call; fixed in db82de4 (the prologue passes zeros), regress/fuzz_stack |
| 2026-12-06 | fuzz_resume | M2 gate smoke (e7bed14), as above | 0.25 | 165k | cov 4299, ft 22892, corpus 4144 | none |
| 2026-12-06 | fuzz_oom | M2 gate smoke (e7bed14), as above | 0.25 | 206k | cov 4300, ft 22701, corpus 4693 | none |
| 2026-12-06 | fuzz_chaos | M2 gate smoke (e7bed14), as above | 0.25 | 209k | cov 4220, ft 24519, corpus 4817 | none |
| 2026-12-06 | fuzz_diff | M2 gate smoke (e7bed14), as above, against wabt | 0.25 | 143k | cov 4264, ft 23396, corpus 4319 | none |
| 2026-12-06 | fuzz_run | M2 gate smoke rerun (db82de4), as above | 0.25 | 85k | cov 4154, ft 21867, corpus 3601 | none |
| 2026-12-06 | fuzz_stack | M2 gate smoke rerun (db82de4), as above | 0.25 | 132k | cov 3080, ft 16173, corpus 1664 | none |
| 2026-12-06 | fuzz_resume | M2 gate smoke rerun (db82de4), as above | 0.25 | 150k | cov 4282, ft 22756, corpus 4308 | none |
| 2026-12-06 | fuzz_oom | M2 gate smoke rerun (db82de4), as above | 0.25 | 207k | cov 4313, ft 22755, corpus 4693 | none |
| 2026-12-06 | fuzz_chaos | M2 gate smoke rerun (db82de4), as above | 0.25 | 256k | cov 4239, ft 24505, corpus 4862 | none |
| 2026-12-06 | fuzz_diff | M2 gate smoke rerun (db82de4), as above, against wabt | 0.25 | 145k | cov 4251, ft 23206, corpus 3934 | none |
| 2026-12-06 | fuzz_run | M2 NaN-order fix (m2-runfix), Mac, clang fuzz tree (ASan+UBSan, wabt), -fork=4, 1216 s, fresh corpus seeded from regress/fuzz_run | 1.4 | 181k | cov 4258 | none after the fix, which was for an earlier fuzz_run finding: plain and optimized NaN payloads differed in F64ADDMULR, the compiler having swapped the operands of a C float add or mul (numeric.cpp guard; tests/wast/nanorder.wast; regress/fuzz_run/f64-chain-r-nan-order and f64-muladdr-nan-order-min) |

The M2 rows are short runs: the review's, the fix branches', and the
gate's 300-second smoke per target. None counts toward G-fuzz's 24
CPU-hours (§9.5), which M4 requires for every 2.0 target. fuzz-regress
replays every finding in every build.

## Hosts

Per milestone, the hosts that ran its gate, and any skipped (§17: a
host that is down doesn't block; every host passes a full gate before
M5).

| Milestone | Host | Result |
|---|---|---|
| M0 | Mac, clang 23 and GCC 16 | Debug and Release: 162/162 |
| M0 | Ubuntu VM, GCC 15 and 12, clang 21 and 17 | Debug and Release: pass (no spec files) |
| M0 | Windows 11 ARM64 VM, x86-64 mingw GCC 16 (emulated) | Debug and Release: pass |
| M0 | rat.local: ppc32, i686, x86-64 cross with QEMU | Debug and Release: pass |
| M0 | XP laptop | skipped: its cmake doesn't run; the i686 mingw target was cross-built on rat and its unit tests passed on the Windows VM |
| M0 | biron.local | skipped: its name didn't resolve |
| M1 | Mac, clang 23 and GCC 16 | Debug and Release: 170/170; spec2 --load --strict-text --strict-swaps: 1599/1599 modules, 719/719 malformed, 2146/2146 invalid; census work max 1.31%, perm 21.17%, scratch 2.28% |
| M1 | Ubuntu VM, GCC 15 and clang 21 | Debug and Release: 167/167 (pre-converted spec2); load gate as on the Mac |
| M1 | Windows 11 ARM64 VM, x86-64 mingw GCC 16 (emulated) | Debug and Release: 167/167; load gate as on the Mac |
| M1 | rat.local: ppc32 big-endian, GCC 15 cross, static, QEMU | Debug and Release: 170/170; load gate as on the Mac |
| M1 | biron.local: x86-64 Windows, w64devkit GCC 16 | Debug and Release: 167/167; load gate as on the Mac |
| M2 round 0 (7dc4834) | Mac, clang 23 and GCC 16 | Debug and Release: 344/344 (116 SIMD spec tests skipped, M3); spec2 non-SIMD 27,416/27,416 optimized, --plain, --canon and --strict-text; load gate 1599/719/2146, swaps 0; ASan+UBSan Debug 327/327; G-sym, G-frame, G-dispatch (arm64 baselines); G-perf missed (mandel about 2.05x, crc32 1.87x, memops 1.75x of wasm3; geomean 1.35x) |
| M2 round 0 | Windows 11 ARM64 VM, x86-64 mingw GCC 16 (emulated) | from the M2 audit: spec2 non-SIMD 90/90 files plain and --canon, api 178/178, tests/wast scripts pass; swashm-unit fails 2 checks (sqrt NaN sign) |
| M2 round 0 | rat.local: ppc32 big-endian, GCC 15 cross, QEMU | from the M2 audit: spec2 non-SIMD 89/90 files, conversions.wast fails 2 (f64.promote_f32 of an sNaN); swashm-unit fails 3 checks |
| M2 round 0 | rat.local, biron.local, XP laptop | dispatch baselines only (M2 fix round): the gate object built by x86-64 GCC 15 (rat), GCC 16 pe-x86-64 (biron) and i686 GCC 16 (XP), counted on the Mac; no full gate run |
| M2 round 0 | Ubuntu VM | not run at round 0's gate |
| M2 review (7dc4834) | Ubuntu VM, GCC 15.2 and clang 21.1 | Debug and Release, -Werror clean: ctest 321/321 in all four trees; spec2 non-SIMD 27,416/27,416 optimized and --plain; wast scripts pass in both modes; frames GCC 96/176 B, clang 128/336 B at -O2/-O0; dispatch with no baseline yet (GNU-15 elf64-littleaarch64 372, Clang-21 394) |
| M2 review | Windows 11 ARM64 VM, x86-64 mingw GCC 16 (emulated) | ctest 320/321: unit fails (sqrt NaN sign); spec2 27,416/27,416 both modes; gate-dispatch passed vacuously on GCC's run.cold (fixed by design-r1) |
| M2 review | rat.local: ppc32 big-endian, GCC 15, static, QEMU | ctest 329/334: unit (promote sNaN, 32-bit memcap test), spec2/conversions and its plain twin, spec2-total, gate-frames-O0 (run() 5216 B); spec2 27,414/27,416 both modes, --canon 27,416; x86-64 cross build ctest 333/334 (unit, sqrt sign) |
| M2 review | biron.local, GCC 16 | ctest 320/321: unit fails (sqrt sign); spec2 27,416/27,416 both modes; frames run() 160/208 B |
| M2 review | XP laptop, i686 GCC 16 (no CMake on XP; direct compile with the CMake flags) | api 178/178; unit fails 3 (sqrt sign twice, the 32-bit memcap test); spec2 27,416/27,416 optimized and --plain; --self-test 125/125; symcheck and stackusage pass on its objects |
| M2 gate (db82de4) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 366/366 (clang), 364/364 (GCC), 116 SIMD spec tests skipped (M3); spec2 non-SIMD 27,416/27,416 optimized and --plain in all four trees; load gate 1599/719/2146, swaps 0, census worst work 1.31%, perm 17.2%, scratch 15.86%; ASan+UBSan Debug 350/355, all but the five static gates, which measure instrumented code; fuzz tree 356/356 with fuzz-regress for all 10 targets; G-sym, G-frame (run() clang 144/336 B, GCC 96/176 B), G-dispatch (clang 378, GCC 596), harden, verifier size; G-perf passed (clang geomean 1.14x, worst memops 1.59x; GCC 1.07x, worst 1.65x); verifier share at most 21.7% of load (bench/vshare.py, 40 modules) |
| M2 gate | Ubuntu VM, GCC and clang | Debug and Release at db82de4: ctest 353/353 (GCC) and 355/355 (clang), 0 warnings; spec2 27,416/27,416 both modes; wast scripts pass. A run at 880bf0e found fuzz_verify's memcpy from a null offset map under UBSan (fixed in e7bed14) |
| M2 gate | Windows 11 ARM64 VM, x86-64 mingw GCC 16 (emulated) | Debug and Release at db82de4: ctest 353/353, 0 warnings; spec2 27,416/27,416 both modes; dispatch 583 (baseline 583); run() 144/208 B |
| M2 gate | rat.local: ppc32 big-endian, GCC 15, QEMU | full run at f0989e6, then unit, api and fuzz-regress rebuilt and rerun at db82de4 (only fuzz harness files changed): those pass in Release and Debug; spec2 27,416/27,416 optimized and --plain, 0 warnings; ctest 352/353: gate-frames-O0 fails, run() 5408 B at -O0 against 3840 B (3488 B before the fused handlers; open, owner core); x86-64 cross build's gate-dispatch 579 |
| M2 gate | biron.local, GCC 16 | Debug and Release at db82de4: ctest 353/353, 0 warnings; spec2 27,416/27,416 both modes; dispatch 583 (the first run failed against the pre-perf baseline 364, re-measured in 9012649) |
| M2 gate | XP laptop | only compiled the -O2 gate object for the pe-i386 dispatch baseline (538) |
| M2 check (84fc498, after G-frame) | Mac, clang 23 and GCC 16 | fresh Debug and Release trees, 0 warnings: ctest 368/368 (clang, with gate-frames-ppc32-O0 run() 2944 B and gate-frames-i686-O0 1228 B), 364/364 (GCC); run() clang 144/336 B; dispatch clang 378; verifier 420 lines, 2 harden sites; spec2 non-SIMD 27,416/27,416 optimized and --plain in all four trees; bench --reps 5, clang: geomean 1.16x of wasm3, worst crc32 1.62x (machine busy) |
| M2 check (f5a4d7a; unit again at 84fc498) | rat.local: ppc32 big-endian, GCC 15, QEMU | Release and Debug, 0 warnings: ctest 353/353, gate-frames-O0 run() 2992 B (589 functions within 3840 B); unit and api pass; spec2 27,416/27,416 optimized and --plain |
| M2 NaN-order fix (m2-runfix) | Windows 11 ARM64 VM, x86-64 mingw GCC 16.2 (emulated) | Release only: gate-dispatch 583 (baseline 583), tests/wast 18/18 both modes with JSON from the Mac (nanorder fails 2/18 on master); the rest of ctest passes |
