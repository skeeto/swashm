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
