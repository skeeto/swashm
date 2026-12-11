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
| 2026-12-07 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.11 | 1584233 | cov 2996, ft 12468, corpus 2310 | none |
| 2026-12-07 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.11 | 2222059 | cov 759, ft 4132, corpus 743 | none |
| 2026-12-07 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.11 | 6355689 | cov 3130, ft 15055, corpus 2949 | none |
| 2026-12-07 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.12 | 191224 | cov 6063, ft 32304, corpus 6108 | none |
| 2026-12-07 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.12 | 40124 | cov 5813, ft 28463, corpus 3485 | none |
| 2026-12-07 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.11 | 58718 | cov 5871, ft 30049, corpus 4233 | none |
| 2026-12-07 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.13 | 68128 | cov 3729, ft 19262, corpus 2038 | none |
| 2026-12-07 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.13 | 78977 | cov 6862, ft 35520, corpus 5195 | none |
| 2026-12-07 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.13 | 77856 | cov 5880, ft 34324, corpus 4874 | none |
| 2026-12-07 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.13 | 70503 | cov 5853, ft 31876, corpus 4646 | none |
| 2026-12-07 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 6621df9+dirty, exit 0, M4 10-minute smoke | 0.13 | 15327 | cov 1681, ft 4113, corpus 164 | none |
| 2026-12-07 | fuzz_verify | M2 G-fuzz (M2 sources, build/fuzz-m2: clang 23, SWASHM_FUZZ, ASan+UBSan), Mac, -fork=2, nice 19, -timeout=25 -rss_limit_mb=4096, seeds fuzz_load and regress; 41,205 s, then 2,011 s from its corpus after the Mac rebooted | 24.0 | 57M | cov 5051, ft 27824, corpus 9121 | none |
| 2026-12-07 | fuzz_resume | M2 G-fuzz, as above; 41,309 + 2,029 s | 24.1 | 12.1M | cov 4380, ft 25887, corpus 6141 | none |
| 2026-12-07 | fuzz_stack | M2 G-fuzz, as above; 41,247 + 2,005 s | 24.0 | 11.4M | cov 3092, ft 17861, corpus 2631 | none |
| 2026-12-07 | fuzz_oom | M2 G-fuzz, as above; 41,329 + 2,032 s | 24.1 | 16.1M | cov 4976, ft 29661, corpus 9667 | none |
| 2026-12-07 | fuzz_chaos | M2 G-fuzz, as above; 41,197 + 2,035 s | 24.0 | 16.1M | cov 4370, ft 28099, corpus 7659 | none |
| 2026-12-07 | fuzz_diff | M2 G-fuzz, as above, plain vs optimized (no wabt); 41,323 + 2,001 s | 24.1 | 11.4M | cov 4314, ft 25794, corpus 5899 | none |
| 2026-12-07 | fuzz_run | M2 G-fuzz, as above: 1,389 s until its finding; then the m2-runfix build, -fork=2 for 24,047 s (stopped by the Mac's reboot) and -fork=3 for 2,915 s (stopped when the budget became 2 CPU-hours) | 16.6 | 4.4M | cov 4442, ft 27406, corpus 4990 | 1: plain and optimized NaN payloads differed for commuted f32/f64 add and mul (the compiler swapped operands); fixed in m2-runfix (operand order pinned), regress/fuzz_run f64-chain-r-nan-order and f64-muladdr-nan-order-min, tests/wast/nanorder.wast |
| 2026-12-07 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 3 rounds, M3+M4 G-fuzz at bbeb5fa | 2.00 | 25818896 | cov 3055, ft 14586, corpus 3039 | none |
| 2026-12-07 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 3 rounds, M3+M4 G-fuzz at bbeb5fa | 2.00 | 47075034 | cov 821, ft 4965, corpus 775 | none |
| 2026-12-07 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 3 rounds, M3+M4 G-fuzz at bbeb5fa | 2.00 | 70477963 | cov 3156, ft 16801, corpus 3308 | none |
| 2026-12-07 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 3 rounds, M3+M4 G-fuzz at bbeb5fa | 1.99 | 3264844 | cov 6093, ft 33924, corpus 6194 | none |
| 2026-12-07 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 3 rounds, M3+M4 G-fuzz at bbeb5fa | 1.98 | 700695 | cov 5979, ft 35573, corpus 5546 | none |
| 2026-12-07 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 3 rounds, M3+M4 G-fuzz at bbeb5fa | 1.98 | 1142064 | cov 5966, ft 33919, corpus 5477 | none |
| 2026-12-07 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 3 rounds, M3+M4 G-fuzz at bbeb5fa | 1.99 | 1082719 | cov 3745, ft 21186, corpus 2595 | none |
| 2026-12-07 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 1 rounds, M3+M4 G-fuzz at bbeb5fa | 0.92 | 686937 | cov 7116, ft 44454, corpus 8273 | 1, harness: smith's hostreenter left the side exec suspended after its outermost stop (§2.2: resumable), so later reentries were BADCALL; fixed in 78e1af4 (abandon it), hardened in 3a4b6e8 (every result checked against §2.2); regress/fuzz_oom/side-stop-suspends |
| 2026-12-07 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 1 rounds, M3+M4 G-fuzz at bbeb5fa | 1.99 | 1718249 | cov 5947, ft 38389, corpus 7972 | none |
| 2026-12-07 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 1 rounds, M3+M4 G-fuzz at bbeb5fa | 2.01 | 1713149 | cov 5910, ft 35900, corpus 7093 | none |
| 2026-12-07 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, bbeb5fa, exit 0, 1 rounds, M3+M4 G-fuzz at bbeb5fa | 0.54 | 99345 | cov 6300, ft 34248, corpus 4615 | 1, harness: P's memories live in its never-freed region, Q's come from the hook, so a dozen re-instantiations ran P alone out of memory; fixed in e91e7c3 (at most 3 instances per input, sized to fit); regress/fuzz_api/instantiate-region-full |
| 2026-12-07 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 725848f, exit 0, 1 rounds, M3+M4 G-fuzz after the harness fixes, at 725848f | 1.99 | 895319 | cov 6017, ft 36996, corpus 6440 | none |
| 2026-12-07 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 725848f, exit 0, 1 rounds, M3+M4 G-fuzz after the harness fixes, at 725848f | 2.02 | 1443782 | cov 6005, ft 35343, corpus 6202 | none |
| 2026-12-07 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 725848f, exit 0, 1 rounds, M3+M4 G-fuzz after the harness fixes, at 725848f | 2.00 | 1369738 | cov 3763, ft 21587, corpus 2821 | none |
| 2026-12-07 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 725848f, exit 0, 1 rounds, M3+M4 G-fuzz after the harness fixes, at 725848f | 1.98 | 1532657 | cov 7182, ft 46723, corpus 8947 | none |
| 2026-12-07 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 725848f, exit 0, 1 rounds, M3+M4 G-fuzz after the harness fixes, at 725848f | 1.98 | 1667581 | cov 5982, ft 39254, corpus 6779 | none |
| 2026-12-07 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 725848f, exit 0, 1 rounds, M3+M4 G-fuzz after the harness fixes, at 725848f | 2.01 | 1674934 | cov 5914, ft 36367, corpus 5887 | none |
| 2026-12-07 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 725848f, exit 0, 1 rounds, M3+M4 G-fuzz after the harness fixes, at 725848f | 1.99 | 425954 | cov 6441, ft 38894, corpus 6506 | none |
| 2026-12-08 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.08 | 1574868 | cov 3017, ft 12129, corpus 2204 | none |
| 2026-12-08 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.08 | 2650556 | cov 783, ft 4168, corpus 705 | none |
| 2026-12-08 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.08 | 4795473 | cov 3150, ft 14953, corpus 2696 | none |
| 2026-12-08 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.09 | 200917 | cov 6150, ft 32092, corpus 6947 | none |
| 2026-12-08 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.09 | 33996 | cov 5843, ft 29855, corpus 3431 | none |
| 2026-12-08 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.08 | 56907 | cov 6028, ft 30426, corpus 4230 | none |
| 2026-12-08 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.09 | 60527 | cov 3761, ft 18576, corpus 1757 | none |
| 2026-12-08 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.09 | 68150 | cov 6982, ft 38489, corpus 5253 | none |
| 2026-12-08 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.09 | 76973 | cov 5892, ft 34358, corpus 4979 | none |
| 2026-12-08 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.08 | 60141 | cov 5935, ft 32542, corpus 4702 | none |
| 2026-12-08 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8a66895+dirty, exit 0, 1 rounds, M5 gate round 2 smoke | 0.09 | 13939 | cov 6113, ft 29031, corpus 2263 | none |
| 2026-12-08 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.08 | 1630914 | cov 3022, ft 12072, corpus 2199 | none |
| 2026-12-08 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.08 | 3478529 | cov 785, ft 4324, corpus 746 | none |
| 2026-12-08 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.08 | 6674277 | cov 3139, ft 14663, corpus 2619 | none |
| 2026-12-08 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.09 | 186732 | cov 6173, ft 31734, corpus 6777 | none |
| 2026-12-08 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.09 | 34848 | cov 5828, ft 29610, corpus 3490 | none |
| 2026-12-08 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.08 | 50262 | cov 6031, ft 30333, corpus 4073 | none |
| 2026-12-08 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.09 | 57739 | cov 3756, ft 18567, corpus 1755 | none |
| 2026-12-08 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.09 | 67335 | cov 6972, ft 38839, corpus 5404 | none |
| 2026-12-08 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.09 | 71124 | cov 5893, ft 34332, corpus 4940 | none |
| 2026-12-08 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.09 | 57378 | cov 5944, ft 32658, corpus 4755 | none |
| 2026-12-08 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ff68029, exit 0, 1 rounds, M5 review gate smoke | 0.09 | 12321 | cov 5994, ft 28275, corpus 2183 | none |
| 2026-12-08 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 2 rounds, M5 G-fuzz at 4263c8a | 2.00 | 25402051 | cov 3080, ft 15315, corpus 3419 | none |
| 2026-12-08 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 1 rounds, M5 G-fuzz at 4263c8a | 1.98 | 52453322 | cov 827, ft 5109, corpus 869 | none |
| 2026-12-08 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 2 rounds, M5 G-fuzz at 4263c8a | 2.00 | 67733353 | cov 3176, ft 17274, corpus 3497 | none |
| 2026-12-08 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 1 rounds, M5 G-fuzz at 4263c8a | 2.01 | 3650445 | cov 6315, ft 35358, corpus 9418 | none |
| 2026-12-08 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 1 rounds, M5 G-fuzz at 4263c8a | 2.00 | 738234 | cov 5995, ft 37157, corpus 6326 | none |
| 2026-12-08 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 1 rounds, M5 G-fuzz at 4263c8a | 1.99 | 1186255 | cov 6132, ft 36293, corpus 6449 | none |
| 2026-12-08 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 1 rounds, M5 G-fuzz at 4263c8a | 2.01 | 1177633 | cov 3781, ft 21796, corpus 2865 | none |
| 2026-12-08 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 1 rounds, M5 G-fuzz at 4263c8a | 2.00 | 1292003 | cov 7211, ft 46969, corpus 8958 | none |
| 2026-12-08 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 1 rounds, M5 G-fuzz at 4263c8a | 2.00 | 1342712 | cov 6074, ft 39382, corpus 7032 | none |
| 2026-12-08 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 1 rounds, M5 G-fuzz at 4263c8a | 1.98 | 1444167 | cov 6020, ft 37351, corpus 6162 | none |
| 2026-12-08 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 4263c8a, exit 0, 2 rounds, M5 G-fuzz at 4263c8a | 2.01 | 379269 | cov 6438, ft 39908, corpus 6035 | none |
| 2026-12-08 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke | 0.08 | 1320314 | cov 3100, ft 13001, corpus 2337 | none |
| 2026-12-08 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke | 0.08 | 2265221 | cov 771, ft 4161, corpus 701 | none |
| 2026-12-08 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke | 0.08 | 5320184 | cov 3178, ft 15142, corpus 2669 | none |
| 2026-12-08 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke | 0.09 | 168152 | cov 6186, ft 31253, corpus 6531 | none |
| 2026-12-08 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke (tail calls and extended constants generated) | 0.09 | 35203 | cov 6059, ft 30479, corpus 3819 | none |
| 2026-12-08 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke (tail calls and extended constants generated) | 0.08 | 57838 | cov 6251, ft 30924, corpus 4570 | none |
| 2026-12-08 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke (tail calls and extended constants generated) | 0.09 | 25167 | cov 4069, ft 19863, corpus 1639 | none |
| 2026-12-08 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke (tail calls and extended constants generated) | 0.09 | 66216 | cov 7134, ft 38134, corpus 5733 | none |
| 2026-12-08 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke (tail calls and extended constants generated) | 0.09 | 92144 | cov 6112, ft 34694, corpus 5578 | none |
| 2026-12-08 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke (tail calls and extended constants generated) | 0.08 | 64579 | cov 6108, ft 32659, corpus 4986 | none |
| 2026-12-08 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 1e3df01+dirty (docs and baselines only), exit 0, 1 rounds, M6 gate smoke (tail calls and extended constants generated) | 0.09 | 12737 | cov 6156, ft 28249, corpus 2397 | none |
| 2026-12-08 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke | 0.08 | 1644078 | cov 3101, ft 12725, corpus 2326 | none |
| 2026-12-08 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke | 0.08 | 2098227 | cov 764, ft 4067, corpus 617 | none |
| 2026-12-08 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke | 0.08 | 7847411 | cov 3189, ft 15008, corpus 2734 | none |
| 2026-12-08 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke | 0.09 | 162180 | cov 6204, ft 31347, corpus 6556 | none |
| 2026-12-08 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke (tail calls and extended constants generated) | 0.09 | 31159 | cov 6130, ft 30445, corpus 3400 | none |
| 2026-12-08 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke (tail calls and extended constants generated) | 0.08 | 55750 | cov 6364, ft 31792, corpus 4323 | none |
| 2026-12-08 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke (tail calls and extended constants generated) | 0.09 | 20534 | cov 4072, ft 20118, corpus 1493 | none |
| 2026-12-08 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke (tail calls and extended constants generated) | 0.09 | 65262 | cov 7237, ft 39902, corpus 5444 | none |
| 2026-12-08 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke (tail calls and extended constants generated) | 0.09 | 72456 | cov 6221, ft 35252, corpus 4829 | none |
| 2026-12-08 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke (tail calls and extended constants generated) | 0.08 | 56177 | cov 6164, ft 32766, corpus 4482 | none |
| 2026-12-08 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, fe3fe36a, exit 0, 1 rounds, M6 gate round 1 smoke (tail calls and extended constants generated) | 0.09 | 13036 | cov 6259, ft 29298, corpus 2248 | none |
| 2026-12-08 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke | 0.08 | 1431483 | cov 3119, ft 12967, corpus 2370 | none |
| 2026-12-08 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke | 0.08 | 2518667 | cov 780, ft 4139, corpus 636 | none |
| 2026-12-08 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke | 0.08 | 6406857 | cov 3189, ft 15011, corpus 2661 | none |
| 2026-12-08 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke | 0.09 | 174960 | cov 6194, ft 31436, corpus 6653 | none |
| 2026-12-08 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke (tail calls and extended constants generated) | 0.09 | 36729 | cov 6132, ft 29609, corpus 3263 | none |
| 2026-12-08 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke (tail calls and extended constants generated) | 0.08 | 52890 | cov 6358, ft 32576, corpus 4440 | none |
| 2026-12-08 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke (tail calls and extended constants generated) | 0.09 | 22795 | cov 4087, ft 20672, corpus 1593 | none |
| 2026-12-08 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke (tail calls and extended constants generated) | 0.09 | 66358 | cov 7224, ft 39894, corpus 5458 | none |
| 2026-12-08 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke (tail calls and extended constants generated) | 0.09 | 84573 | cov 6222, ft 36041, corpus 5011 | none |
| 2026-12-08 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke (tail calls and extended constants generated) | 0.08 | 59338 | cov 6171, ft 33186, corpus 4540 | none |
| 2026-12-08 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 47402f4a, exit 0, 1 rounds, M6 gate round 2 smoke (tail calls and extended constants generated) | 0.09 | 13216 | cov 6353, ft 29634, corpus 2328 | none |
| 2026-12-09 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=3, nice 19, f8f38561, exit 0, 1 rounds, wasm3 (libm3.a from ~/src/wasm3 28ecb9a, -Dd_m3GuardedMemory=0, ASan+UBSan) and wabt: of the 7,120 corpus files, 285 make modules with tail calls or extended constants, 210 of them without SIMD, which wasm3 runs; the fuzz_diff seed corpus replayed with lead bytes 1-3, 2,178 inputs, 1,635 with them, 1,616 in wasm3, none differ | 1.01 | 706725 | cov 6299, ft 37581, corpus 7804 | none |
| 2026-12-09 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 2 rounds, M6 G-fuzz at 8565ce4f | 2.00 | 28424748 | cov 3172, ft 15295, corpus 3305 | none |
| 2026-12-09 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 1 rounds, M6 G-fuzz at 8565ce4f | 1.99 | 51244225 | cov 824, ft 4963, corpus 1093 | none |
| 2026-12-09 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 2 rounds, M6 G-fuzz at 8565ce4f | 2.00 | 80325744 | cov 3211, ft 17204, corpus 3336 | none |
| 2026-12-09 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 1 rounds, M6 G-fuzz at 8565ce4f | 2.01 | 3709028 | cov 6426, ft 35193, corpus 9172 | none |
| 2026-12-09 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 1 rounds, M6 G-fuzz at 8565ce4f | 2.03 | 1196165 | cov 6315, ft 38821, corpus 8109 | none |
| 2026-12-09 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 1 rounds, M6 G-fuzz at 8565ce4f | 2.02 | 1935558 | cov 6477, ft 38092, corpus 7706 | none |
| 2026-12-09 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 1 rounds, M6 G-fuzz at 8565ce4f | 2.01 | 382488 | cov 4234, ft 23752, corpus 3192 | none |
| 2026-12-09 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 1 rounds, M6 G-fuzz at 8565ce4f | 2.02 | 2358428 | cov 7482, ft 47592, corpus 9593 | none |
| 2026-12-09 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 1 rounds, M6 G-fuzz at 8565ce4f | 2.00 | 2126858 | cov 6413, ft 41081, corpus 8395 | none |
| 2026-12-09 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 1 rounds, M6 G-fuzz at 8565ce4f | 2.02 | 2167512 | cov 6256, ft 38132, corpus 7812 | none |
| 2026-12-09 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, 8565ce4f, exit 0, 1 rounds, M6 G-fuzz at 8565ce4f | 2.02 | 453521 | cov 6684, ft 39652, corpus 7056 | none |
| 2026-12-11 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 2 rounds, M7 G-fuzz at d9a2bdd7 | 2.00 | 29781573 | cov 3312, ft 16113, corpus 3436 | none |
| 2026-12-11 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 1 rounds, M7 G-fuzz at d9a2bdd7 | 1.98 | 64792777 | cov 818, ft 5101, corpus 1168 | none |
| 2026-12-11 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 2 rounds, M7 G-fuzz at d9a2bdd7 | 2.00 | 93694145 | cov 3263, ft 17801, corpus 3592 | none |
| 2026-12-11 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 1 rounds, M7 G-fuzz at d9a2bdd7 | 2.00 | 4670487 | cov 6887, ft 38685, corpus 10500 | none |
| 2026-12-11 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 2 rounds, M7 G-fuzz at d9a2bdd7 | 2.00 | 1041626 | cov 6951, ft 42202, corpus 6425 | none |
| 2026-12-11 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 1 rounds, M7 G-fuzz at d9a2bdd7 | 2.00 | 1790109 | cov 7132, ft 41829, corpus 8599 | none |
| 2026-12-11 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 1 rounds, M7 G-fuzz at d9a2bdd7 | 2.00 | 264603 | cov 4636, ft 26022, corpus 3262 | none |
| 2026-12-11 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 2 rounds, M7 G-fuzz at d9a2bdd7 | 1.98 | 2152814 | cov 8066, ft 51270, corpus 9341 | none |
| 2026-12-11 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 1 rounds, M7 G-fuzz at d9a2bdd7 | 2.01 | 2247695 | cov 7045, ft 44886, corpus 9241 | none |
| 2026-12-11 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 1 rounds, M7 G-fuzz at d9a2bdd7 | 2.02 | 1542684 | cov 6820, ft 42087, corpus 8508 | none |
| 2026-12-11 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=2, nice 19, d9a2bdd7, exit 0, 1 rounds, M7 G-fuzz at d9a2bdd7 | 1.99 | 387110 | cov 7336, ft 42976, corpus 7405 | none |

The M2 G-fuzz rows are the full M2 campaign, which passes G-fuzz for
every M2 target (2 CPU-hours each; most ran the old 24). Its one
finding is fixed and in fuzz-regress.

The M3+M4 G-fuzz rows at bbeb5fa pass for fuzz_load, fuzz_json,
fuzz_validdiff and fuzz_verify, which haven't changed since. Its two
findings were harness bugs, not library bugs; their fixes and the
hardening after them changed smith and every target on it, so those
seven targets ran their budget again, in the rows after these.

G-fuzz at M5 is open: no target has run its budget on the M5 library.
The M5 gate (rounds 1 and 2, 1e53f04 and 8a66895) and the gate after
the M5 review (ff68029) ran only the 300-second smoke of every target
(round 2's and the review gate's rows above, round 2's built from a
checkout with uncommitted doc edits; round 1's, at 410e963, went
unrecorded: 13.7k to 7.07M executions per target, no findings), which
doesn't count, and recorded G-fuzz as owed at the release commit.
Since the last budget rows (bbeb5fa, 725848f), M5 changed the library
(18 files under src/, defs.cpp, interp.cpp, xlat.cpp, verify.cpp,
every h_*.inc and irops*.inc, simd.cpp) and fuzz_verify's oracle
(slowverify.cpp, fuzz_verify.cpp), so every target owes its 2
CPU-hours, fuzz_json included: its parser and runner haven't changed
since bbeb5fa, but its binary links the library, and -O counts that.
`fuzz/campaign.sh -O 2` lists what is owed and exits 1 while anything
is; at 63c0979 and at ff68029 (the review's fixes merged) it prints
all eleven. The M5 review's fixes have landed (ff68029), so the budget
can run now, before the release commit, as `fuzz/campaign.sh -t owed
-j 2 -p 4 2`, and M5 isn't complete until `-O` passes. It ran at
4263c8a (the review gate's ff68029 plus the armhf frame gate): the
M5 G-fuzz rows, all eleven clean, and `-O 2` passes.

The M6 gate's rows (1e3df01, the merge of the four M6 branches plus
glue; the checkout had uncommitted doc and baseline edits only) are the
300-second smoke of every target. The seven smith targets generated
tail calls and extended constants (smith's lead byte; fuzz_api and
fuzz_oom without the peer instance). M6 changed the library and smith,
so every target owes its 2 CPU-hours again (`fuzz/campaign.sh -O 2`).

The M6 gate round 1 rows (fe3fe36a, round 0's m6 with the three round-1
fix branches merged; the corpus is the migrated one, with smith's lead
byte) are the same 300-second smoke, all clean, the seven smith targets
again generating tail calls and extended constants. They don't count
either: G-fuzz's 2 CPU-hours stay owed for all eleven targets on the M6
library, to run with `fuzz/campaign.sh -t owed 2` once m6 is final.

The M6 gate round 2 rows (47402f4a: round 1's m6 with
`m6-fix-tail-r2` merged and the GNU-16 arm64 dispatch baseline
re-recorded) are the same 300-second smoke, all clean. They don't count
toward G-fuzz either.

The other M2 rows are short runs: the review's, the fix branches', and the
gate's 300-second smoke per target. None counts toward G-fuzz's budget
(§9.5: 2 CPU-hours per target since 2026-12-07, 24 before), which M4
requires for every 2.0 target. fuzz-regress
replays every finding in every build.

The M4 10-minute rows are the smoke of every target, M4's fuzz_api
included, through fuzz/campaign.sh (-j 1 -p 6, 0.1667 CPU-hours, so
600 s each, six at a time beside the M2 campaign at nice 19, load
average about 33), seeded from fuzz/corpus and fuzz/regress. Their
CPU hours are /usr/bin/time's user + sys. None counts toward G-fuzz.

### M4 fuzz: G-oom, oracles, seeds and the campaign script

- G-oom (§9.7). fuzz_oom now sweeps every input that is a module
  ("\0asm..."): a reference load, then a load failing allocation k for
  k = 1, 2, ... until one completes, each injected failure proven to
  fire (swashm_newstore probes) and to end in SWASHM_OOM or the
  reference's own failure, and a retry in the same arena required to
  match the reference; then the same over instantiate, with imports
  matched to the module's types, and over a zero-argument call of
  every export. Above k = 4096 the sweep strides by k/1024 (a 0.1%
  sample of the deeper allocations): br_table.0.wasm makes 33,588
  allocations in its load, and the full sweep, quadratic, took 42 s
  in Release and about 9 minutes under ASan; strided, 6,250 runs.
  CTests gate-oom/spec2 and gate-oom/wast (label gate-oom) replay the
  converted spec2 tree and tests/wast through swashm-replay-oom: 5,820
  spec2 inputs in about 13 s (Release). Under ASan+UBSan (build/fuzz,
  libFuzzer -runs=0) all 5,885 spec2 and wast modules swept clean:
  283 s wall, 187 s user, slowest unit 103 s. Sweep depths: loads up to
  33,588 allocations, instantiation 3, calls 2.
- fuzz_oom's other inputs (mode byte, k, then smith bytes or a raw
  module) now judge by whether the failure fired: unfired, the result
  equals the uninjected one; fired, it is SWASHM_OOM (and a second
  instantiation succeeds as the reference did) or, with a start
  function, the start's own outcome. Before, raw modules with imports
  always trapped "unknown import" in setup, so the raw mode tested
  almost nothing.
- Oracle review of the 2.0 targets. fuzz_load, fuzz_resume,
  fuzz_stack and fuzz_chaos: strong (exact differential or invariant
  oracles), no change. fuzz_run now also compares the plain and
  optimized backtraces of every call that doesn't complete (same
  frames, function indexes and offsets) and checks each frame (a
  function, host frames exactly those without an instance, offsets in
  the module). The gap: no target touched swashm_backtrace, callraw,
  define, defineinstance, resolve, externtype, tablegrow, tableset,
  release or the swashm_Alloc hook. New target fuzz_api covers them:
  one smith module in a region store (swashm_call) and in a hooked
  store (linker imports, swashm_callraw), operations drawn from the
  input (calls, resumes, abandons, fuel, interrupts, global, table and
  memory reads and writes, growth, externs, re-instantiation) with
  both stores required to agree on results, backtraces, fuel and
  state hashes; misuse (wrong-kind and foreign objects, bad raw calls,
  short resolve buffers) must answer BADCALL, 0 or -1 and change
  nothing; a hooked store's memory never moves, grows zeroed, and
  swashm_release returns every byte to the hook.
- Harness bugs found on the way, all in M4's own files: fuzz_oom's
  imported zero values left the upper bytes of the swashm_Val union
  uninitialized (`{type, {}}` sets only .i32), so newglobal sometimes
  failed at random; fuzz_api picked wrong-kind pointers that were
  sometimes the real object, and early misuse raw calls could run;
  fuzz_run's first frame check used the module's length for the twin's
  frames. No swashm bugs.
- Seeds (fuzz/corpus/TARGET, 11 targets, about 11,000 files, 4.3 MB).
  Candidates: spec2 and tests/wast modules (for fuzz_oom also behind a
  raw-mode header), fuzz/regress, and build/campaign-m2's corpora, each
  as-is and behind a 0 byte; -merge=1, then -set_cover_merge=1 of
  files no larger than 768 B (smith targets), 1 KiB (oom), 1.5 KiB
  (verify) or 32 KiB (json), keeping 85-98% of each full merge's
  edges. The set cover kept none of the as-is modules for fuzz_oom
  (round 1 adds them; see below). fuzz_api's 89 seeds were the set
  cover of its smoke corpus (round 1 replaces them).
- fuzz/campaign.sh builds build/fuzz if needed and runs every target
  for a CPU-hour budget (-fork=J, -max_total_time = budget / J, nice
  19, /usr/bin/time -p), collecting artifacts in DIR/art/TARGET and
  appending one ledger row per target. It never signals any process.

### M4 review, fuzz round 1 (m4b-fix-fuzz-r1)

- G-oom's call oracle was status-only: a grow that reported success
  after an injected OOM without growing passed every ctest. The sweep
  (and the one-case mode's step 6) now runs the calls uninjected in a
  fresh store first and compares each call's computed outcome (status,
  trap, fuel, results, exported globals, memory 0's bytes) and the
  sizes it left (memory 0, exported memories and tables): equal when
  the failure didn't fire; when it did, equal up to the first call that
  computed differently, and never the same computation with different
  sizes. A retried instantiation after an OOM must put its instance and
  memory at the reference's region offsets, so an OOM that consumes
  region space fails (it passed before; only unit_store caught it).
- fuzz/regress/fuzz_oom gains sweep modules for load and call sites no
  suite module reached: sweep-names (wat2wasm --debug-names),
  sweep-names-odd (duplicate and out-of-range indexes, a second name
  section), sweep-names-custom, sweep-nest-valid and -invalid (80
  nested blocks, past the 64 Nesting bits), sweep-grow-relocate, and
  sweep-grow-table and sweep-grow-memory, which fill the 48 MiB
  region so that a grow can't double but fits at its size, the only
  way the fallback allocations (store.cpp memgrow and tablegrow) are
  reached under injection. Mutants each of these now catch, all of
  which passed every ctest before: names dropped on OOM (module.cpp),
  memory.grow and table.grow claiming success on a refused first or
  fallback allocation, an instantiate OOM leaking region space.
  sweep-grow-table, in WAT (sweep-grow-memory is alike, with 4 memory
  steps of 31 pages, the newer grow, 14 grows of table g by 250,000,
  then memory.grow 1):

      (module
        (table $a (export "a") 0 funcref)
        (table $f (export "f") 0 funcref)
        (func $step (result i32)
          (table.grow $a (ref.null func) (i32.const 250000)))
        (func $f (result i32) (table.grow $f (ref.null func) (i32.const 1)))
        (func $one (result i32) (table.grow $a (ref.null func) (i32.const 1)))
        (func $size (result i32) (table.size $a))
        ;; exports step0..step9 of $step, then newer, one, size
      )

- fuzz_oom's one-case mode takes the NAMES, CUSTOM and CANONNAN load
  flags from mode bits 1-3, so libFuzzer reaches the flagged paths.
- Seeds: fuzz/corpus/fuzz_oom adds 437 as-is modules (spec2 and
  tests/wast modules under 1 KiB plus the sweep modules, set-cover
  merged against the existing corpus), so a campaign starts in the
  sweep mode. fuzz/corpus/fuzz_api is now the set cover of the old
  seeds with fuzz_run's and fuzz_resume's corpora through fuzz_api
  (800 seeds, median 471 B): the old 1-4 byte seeds all made the same
  one-function module, and a callraw mutant that dropped a result slot
  survived a 4-minute run from them (review); it fails at once on the new ones.
  fuzz/regress/fuzz_api (20 of them, 4 that catch that mutant) gives
  fuzz_api a fuzz-regress test. The 5 JSON scripts misfiled in
  fuzz_load are gone, and the fuzz_json seeds' source_filename paths
  are relative.
- campaign.sh: a target's result comes from its artifacts (any crash-,
  timeout-, oom- or leak- file fails the campaign), since libFuzzer
  with -fork exits with a child's raw wait status, truncated to 0; the
  budget is CPU time, in rounds that resume the corpus until 99% of it
  is spent (before, -max_total_time was the whole wall-clock budget,
  and the M4 smoke rows above got 66-78% of theirs); the ledger row
  names the commit built, not the checkout's HEAD at the end; fuzz_oom
  runs with -timeout=600 (sweeping an 8 KiB module takes over a minute
  under ASan on a busy machine), fuzz_api with -len_control=0.

### M6 fuzz round 1 (m6-fix-fuzz-r1)

- Corpus and smith's lead byte. M6's smith reads a 3.0 feature choice
  from its first input byte (0: none, the 2.0 generator byte for
  byte), and the fuzz/regress inputs gained a 0 in front, but
  fuzz/corpus did not: each seed of the seven targets on smith lost its
  first byte to the choice and made some other module, in a random
  feature set, so the corpus no longer held what it was merged for.
  Now every input of fuzz_api, fuzz_chaos, fuzz_diff, fuzz_resume,
  fuzz_run and fuzz_stack has a 0 in front, and every fuzz_oom input
  in smith mode (not a raw module, at least 8 bytes, mode even, 2,708
  of 3,857) a 0 after its 7 case bytes. The new fuzz/corpusdigest.cpp
  (CTest fuzz-corpus-digest, label fuzz-regress) digests the modules
  smith makes from each target's corpus, with the input less the lead
  byte, against fuzz/corpus.digest. The file was recorded with -0
  (features 0, no lead byte) from the unmigrated corpus, and M5's
  smith (356b950) gives the same digests from it, so the migrated
  corpus makes exactly M5's modules and harness choices; the
  unmigrated corpus fails the test.
- fuzz/corpus/fuzz_load gains 179 modules with tail calls and extended
  constants: spec3's return_call, return_call_indirect, global and
  data modules and tests/wast's extconst, extconst2, tailcall and
  tailcallfuel ones, named by SHA-1. Every corpus replays clean through
  the replayers (clang Debug).
- gate-oom/spec3 sweeps the converted spec3 tree (default features, so
  tail calls and extended constants) beside gate-oom/spec2 and
  gate-oom/wast: 5,652 modules, 6 s in clang Debug. fuzz-seeds/spec3/
  fuzz_load and fuzz_json replay it, and swashm-fuzz-seeds copies the
  spec3 tree into spec3/ under seeds/fuzz_load and seeds/fuzz_json.

### M7 fuzz round 9 (m7-fix-fuzz-r9)

- G-fuzz is owed on M7. Every M7 row above is a 300-second smoke
  (0.08-0.09 CPU h, -fork=1), and none counts. M7 changed the library
  and smith, so `fuzz/campaign.sh -O 2` lists all eleven targets as
  owing their 2 CPU-hours since 8565ce4f (17 to 23 changed files
  each). Run `fuzz/campaign.sh -t owed -j 2 -p 4 2` on the final M7
  library, from the corpus below, when the Mac is idle; M7 is not
  done until `-O 2` passes (design §12.2's M7 result and §17).
- M7 seeds. Every smith target's corpus held only lead byte 0 (2.0's
  modules): replaying corpus and regress made 0 `memxop` calls in
  `fuzz_run`, and a 180 s campaign reached M7 in 2.5% of `fuzz_diff`'s
  executions (the M7 review's instrumented build). Candidates were a
  copy of each input with its lead byte set, cycling 0x04-0x0f
  (multi-memory, memory64, both, each with every M6 choice) where the
  target configures M7, and 0x01-0x03 for fuzz_api and fuzz_chaos,
  which configure only M6's features; fuzz_oom's byte is data[7], for
  its 2,708 smith-mode inputs. For fuzz_load, fuzz_verify and
  fuzz_validdiff, the 764 distinct modules of the converted spec3
  memory64/, multi-memory/ and simd_memory-multi files. libFuzzer's
  -merge=1 (clang 23, SWASHM_FUZZ, wabt) over each target's corpus
  and regress set kept the ones with new coverage, named by SHA-1:
  fuzz_run 411, fuzz_resume 524, fuzz_diff 526, fuzz_stack 150,
  fuzz_oom 589, fuzz_api 335, fuzz_chaos 507, fuzz_load 67,
  fuzz_verify 135, fuzz_validdiff 26. The old inputs are unchanged.
- Coverage from the seeds. Replaying them in that instrumented build:
  `fuzz_run` 235,641 `memxop` calls, 72 CALLI64 and 21 TCALLI64;
  `fuzz_diff` 474 M7 modules of 1,265, all agreeing with wabt. The
  load-level corpora's modules that load only with the M7 bits went
  from 2, 2 and 3 to 59, 112 and 20 (fuzz_load, fuzz_verify,
  fuzz_validdiff).
- fuzz-corpus-digest also checks that each 3.0 feature a target
  configures (tail calls, the peer, extended constants, multi-memory,
  memory64) is used by at least 32 of its corpus's modules
  (corpusdigest.cpp's MINUSES), with the counts on stderr. The old
  corpus fails it on every target (0 for every feature); the new one
  has 40 to 328 per feature and target. fuzz/corpus.digest is
  re-recorded from corpusdigest's output.
- M7 seeds for fuzz_api and fuzz_chaos (gate round 9). Once
  m7-fix-smith-r9 configured M7 for both, their corpora had no M7
  module (fuzz-corpus-digest: 0 multi-memory and memory64 inputs).
  Candidates as above with lead bytes 0x04-0x0f, -merge=1 with the
  merged library's fuzz tree kept fuzz_api 459 and fuzz_chaos 534
  (176/202 and 230/246 inputs using multi-memory/memory64). Their two
  corpus.digest lines are re-recorded; the rest are unchanged.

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
| M4 fuzz (m4-fuzz) | Mac, clang 23 and GCC 16 | Debug and Release from fresh trees, 0 warnings: ctest 373/373 (clang), 366/366 (GCC), gate-oom/spec2 and gate-oom/wast passing in all four (11-30 s for spec2); build/fuzz (clang, wabt) fuzz-regress 10/10 |
| M4 fuzz | Ubuntu VM, Windows VMs, rat.local, biron.local, XP laptop | not run by the fuzz agent: the M4 fuzz changes are harness, test registration and script files only; the gate hosts run at the M4 gate |
| M4 gate round 0 (b4bb4ce) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 1369/1369 (clang), 1362/1362 (GCC), static gates included; ASan+UBSan 1364/1369 (the five static gates); fuzz tree 1358/1358; spec2 52,893/52,893 optimized and --plain, --strict-text, in all five; every §9.2 mode; G-oom clean; digest eb48a03ae5d0b094; G-perf geomean 1.11x wasm3; 5-minute ASan+UBSan smoke of 11 targets clean |
| M4 gate round 0 (b4bb4ce) | Ubuntu VM, GCC 15 and clang 21 | matrix Debug and Release, 0 warnings: ctest 1344/1344 (GCC), 1351/1351 (clang); spec2 both modes; digest as on the Mac. MSan unit, api, spec2; TSan interrupt x5 and api; -O0 spec2 in 0.42-0.56 s; ASan+UBSan GCC and clang unit, api, fuzz-regress (GCC after the smith LeakSanitizer fix), spec2 |
| M4 gate round 0 (b4bb4ce) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix Debug and Release, 0 warnings: ctest 1343/1343; spec2 both modes; digest as on the Mac |
| M4 gate round 0 (e1d6f57) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix Debug and Release, 0 warnings: Release ctest 1350/1350 (gate-oom 1209 s and 472 s), Debug 1348/1350 (gate-oom timed out at 1800 s; no longer registered under an emulator, 0895703); spec2 both modes; digest as on the Mac. UBSan with its runtime, GCC dynamic (b4bb4ce): spec2 52,893/52,893 both modes |
| M4 gate round 0 | biron.local, XP laptop | skipped: biron's name didn't resolve, the XP laptop's port 22 timed out; both owe a full gate before M5 |
| M4 round 1 (c30b9b7: m4's library, remote fixes) | biron.local, GCC 16 | tools/remote matrix Debug and Release, 0 warnings: ctest 1360/1360 in both (modes included); spec2 52,893/52,893 optimized and --plain; matrix digest `b4eb7053...` as on the other four hosts |
| M4 round 1 (c30b9b7) | XP laptop, i686 GCC 16 (no CMake; xpconfig) | matrix Debug and Release, 0 warnings, runners -nostdlib++: unit 395,850/395,850, api and api-plain 511/511, --self-test 180/180; spec2 52,893/52,893 optimized and --plain; matrix digest `b4eb7053...`; --strict-text --strict-swaps, --plain, --chunk 1, 7 and 1000, --reenter and --reenter --chunk 7 digest eb48a03ae5d0b094, --canon and --canon --plain 89ef23981d16b0e7. --alloc fails in both: simd_align.wast, 10 of its 46 modules out of memory at instantiation (18 commands), the hook's 64 MiB reservation per memory having used up XP's 2 GiB of address space; open, owner runner. The M3 and M4 gate otherwise passes on both hosts |
| M4 gate round 1 (86e4c6b, f04140b) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 1403/1403 (clang), 1396/1396 (GCC); ASan+UBSan 1398/1403 (the five static gates); fuzz tree 1404/1404, fuzz-regress 11/11; spec2 52,893/52,893 optimized and --plain, text 0; mode digests equal over spec2 and tests/wast; matrix digest `b4eb7053...`. Smoke: 11 targets, 300 s each, -fork=1, ASan+UBSan, 0 findings (6k to 5.5M executions) |
| M4 gate round 1 (b152e21) | Ubuntu VM, GCC 15 and clang 21 | matrix Debug and Release, 0 warnings: ctest 1381/1381 (GCC), 1388/1388 (clang); digest as on the Mac. ASan+UBSan GCC 1361/1361, clang passing after f04140b (smith-census leaked without the volatile pointer); MSan Release unit, api, api-plain, interrupt, spec2 both ways; TSan interrupt x5 and api; -O0 spec2 both ways 0.56-0.64 s |
| M4 gate round 1 (86e4c6b) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix Debug and Release, 0 warnings: ctest 1379/1379; spec2 both ways; digest as on the Mac (at b152e21 gate-static-selftest failed on the console code page, fixed in 86e4c6b) |
| M4 gate round 1 (86e4c6b) | biron.local, GCC 16 | matrix Debug and Release, 0 warnings: ctest 1403/1403; spec2 both ways; digest as on the Mac (at b152e21 the build failed on the non-ASCII run/unicode copy, fixed in 4b3ca10) |
| M4 gate round 1 (b152e21) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix Debug and Release, 0 warnings: ctest 1392/1392; spec2 both ways; digest as on the Mac |
| M4 gate round 1 (b152e21) | XP laptop, i686 GCC 16 (xpconfig) | matrix Debug and Release, 0 warnings: unit 395,850/0, api and api-plain 609/609, --self-test 182/182, spec2 52,893/52,893 both ways, digest as on the Mac; modes FAIL: --alloc runs simd/simd_align.json out of address space (10 instantiations OOM, 18 commands fail), every other mode's digest equal; open, runner |
| M4 gate round 2 (c6c8b1d) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 1406/1406 (clang), 1399/1399 (GCC); ASan+UBSan 1401/1406 (the five static gates); fuzz tree 1407/1407, fuzz-regress included; spec2 52,893/52,893 optimized and --plain, text 0; mode digests (--alloc32 included) equal over spec2 and tests/wast; matrix digest `b4eb7053...`. Smoke: 11 targets, 300 s each, -fork=1, ASan+UBSan, 0 findings (16k to 4.7M executions) |
| M4 gate round 2 (c6c8b1d) | Ubuntu VM, GCC 15 and clang 21 | matrix Debug and Release, 0 warnings: ctest 1384/1384 (GCC), 1391/1391 (clang); digest as on the Mac. ASan+UBSan GCC 1364/1364, clang 1367/1367, spec2 both ways; MSan Release unit, api, api-plain, interrupt, spec2 both ways; TSan interrupt x5 and api; -O0 spec2 both ways 0.76-0.86 s |
| M4 gate round 2 (c6c8b1d) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix Debug and Release, 0 warnings: ctest 1382/1382; spec2 both ways; digest as on the Mac |
| M4 gate round 2 (c6c8b1d) | biron.local, GCC 16 | matrix Debug and Release, 0 warnings: ctest 1406/1406; spec2 both ways; digest as on the Mac |
| M4 gate round 2 (c6c8b1d) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix Debug and Release, 0 warnings: ctest 1395/1395; spec2 both ways; digest as on the Mac |
| M4 gate round 2 (c6c8b1d) | XP laptop, i686 GCC 16 (xpconfig) | matrix Debug and Release, 0 warnings: unit 395,850/0, api and api-plain 609/609, --self-test 186/186, spec2 52,893/52,893 both ways, digest as on the Mac; modes pass, --alloc included (the 512 MiB per-file budget): digest eb48a03ae5d0b094, canon 89ef23981d16b0e7. The M3 and M4 gate passes on both hosts |
| M4 tip (a1ef0ad), after the G-fuzz fixes | biron.local, rat.local, XP laptop | library unchanged since the gate; tests/api.c gains test_suspendother (pool 72 MiB): biron ctest 1406/1406, rat 1395/1395 both builds, XP api and api-plain 662/662, unit 395,850/0, modes pass; one digest b4eb7053… over all six configurations. Mac clang and GCC debug: api, api-plain, api-c99 pass |
| M5 gate round 1 (1e53f04; matrix at 410e963, library as at 1e53f04) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 1414/1414 (clang), 1407/1407 (GCC); ASan+UBSan 1409/1414 (the five static gates); fuzz tree 1415/1415, fuzz-regress 11/11; spec2 52,893/52,893 optimized and --plain, --strict-text --strict-swaps, text 0, swaps 0, in all six trees; every mode's digest equal (spec2 eb48a03ae5d0b094, canon 89ef23981d16b0e7); G-oom; static gates; matrix 24/24, digest `b4eb7053...` as at M4; smoke 11 targets, 300 s each, clean. G-perf FAIL: fuel cost of one kernel over 10% (hostcall 1.106x with clang) |
| M5 gate round 1 (410e963) | Ubuntu VM, GCC 15 and clang 21 | matrix 24/24, digest as on the Mac. ASan+UBSan GCC 1372/1372, clang 1375/1375, spec2 both ways; MSan Release unit, api, api-plain, interrupt, spec2 both ways; TSan interrupt x5 (22.7k-22.9k random stops, 0 reports) and api 662/662; -O0 spec2 both ways 0.50 s (GCC), 0.58 s (clang) |
| M5 gate round 1 (410e963) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 12/12, digest as on the Mac |
| M5 gate round 1 (410e963) | biron.local, GCC 16 | matrix 12/12, digest as on the Mac. G-perf on LP 10: FAIL, fuel cost over 10% on hostcall (1.109x) and matmul (1.107x) |
| M5 gate round 1 (410e963) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix 12/12: ctest 1403/1403 Debug and Release; digest as on the Mac. UBSan, GCC dynamic: spec2 52,893/52,893 optimized and --plain, 0 runtime errors |
| M5 gate round 1 (410e963) | XP laptop, i686 GCC 16 (xpconfig) | matrix 18/18, the full profile: modes pass, digest eb48a03ae5d0b094, canon 89ef23981d16b0e7; digest as on the Mac |
| M5 gate round 2 (8a66895, docs 63c0979) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 1414/1414 (clang), 1407/1407 (GCC); ASan+UBSan 1409/1414 (the five static gates); fuzz tree 1415/1415, fuzz-regress 11/11; spec2 52,893/52,893 optimized and --plain, text 0, swaps 0, in all six trees; every mode's digest equal (spec2 eb48a03ae5d0b094, canon 89ef23981d16b0e7); G-oom; static gates; matrix 24/24, digest `b4eb7053...`; smoke 11 targets, 300 s each, clean (the rows above). G-perf passes at niceness 0, fuel per kernel at best of 61 (worst clang fib 1.055x, GCC vm 1.085x). G-fuzz not run: owed (see the campaigns' notes) |
| M5 gate round 2 (8a66895) | Ubuntu VM, GCC 15 and clang 21 | matrix 24/24, digest as on the Mac. ASan+UBSan GCC 1372/1372, clang 1375/1375, spec2 both ways; MSan Release unit, api, api-plain, interrupt, spec2 both ways; TSan interrupt x5 (22.8k-23.0k random stops, 0 warnings) and api (814 checks); -O0 spec2 both ways 0.50 s (GCC), 0.58 s (clang) |
| M5 gate round 2 (8a66895) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 12/12, digest as on the Mac |
| M5 gate round 2 (8a66895) | biron.local, GCC 16 | matrix 12/12, digest as on the Mac. G-perf on LP 10 passes: fuel worst crc32 1.094x and 1.098x (best of 15 and 31) |
| M5 gate round 2 (8a66895) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix 12/12: ctest 1403/1403 Debug and Release; digest as on the Mac. UBSan, GCC dynamic: spec2 52,893/52,893 optimized and --plain, 0 runtime errors |
| M5 gate round 2 (8a66895) | XP laptop, i686 GCC 16 (xpconfig) | matrix 18/18, the full profile: modes pass, digest eb48a03ae5d0b094, canon 89ef23981d16b0e7; digest as on the Mac. Every host has passed a full gate (§17) |
| M5 review gate (ff68029) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 1425/1425 (clang), 1416/1416 (GCC); ASan+UBSan 1419/1425 (the six static gates); fuzz tree 1427/1427, fuzz-regress included; spec2 52,893/52,893 optimized and --plain, --strict-text --strict-swaps, text 0, swaps 0, in all six trees; every mode's digest equal (spec2 eb48a03ae5d0b094, canon 89ef23981d16b0e7, tests/wast 75d4c00091487375); G-oom; static gates; matrix 24/24, digest `b4eb7053...`; smoke 11 targets, 300 s each, clean (the rows above). G-perf passes at niceness 0 (load 2.3-6.9 from other sessions), fuel per kernel at best of 61 (worst clang hostcall 1.036x on the rerun, 1.140x on the first pass at load 5.4-6.9; GCC sha256 1.030x). G-fuzz owed: `campaign.sh -O 2` lists all eleven |
| M5 review gate (ff68029) | Ubuntu VM, GCC 15 and clang 21 | matrix 24/24, digest as on the Mac. ASan+UBSan GCC 1380/1380, clang 1385/1385, spec2 both ways; MSan Release unit, api, api-plain, interrupt, spec2 both ways; TSan interrupt x5 (23.4k-24.0k random stops, 0 warnings) and api (814 checks); -O0 spec2 both ways 0.54 s (GCC), 0.62 s (clang) |
| M5 review gate (ff68029) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 12/12: ctest 1411/1411 Debug and Release; digest as on the Mac |
| M5 review gate (ff68029) | biron.local, GCC 16 | matrix 12/12: ctest 1435/1435; digest as on the Mac. G-perf on LP 10 passes: speed 0.71x, fuel 1.011x, worst crc32 1.099x (best of 61) |
| M5 review gate (ff68029) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix 12/12: ctest 1412/1412 Debug and Release; digest as on the Mac. UBSan, GCC dynamic: spec2 52,893/52,893 optimized and --plain, 0 runtime errors |
| M5 review gate (ff68029) | XP laptop, i686 GCC 16 (xpconfig) | matrix 18/18, the full profile: modes pass, digest eb48a03ae5d0b094, canon 89ef23981d16b0e7; digest as on the Mac |
| M6 gate round 0 (1e3df01; glue c68e3da) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3431/3431 (clang), 3422/3422 (GCC); ASan+UBSan 3425/3431 (the six static gates); fuzz tree 3433/3433, fuzz-regress included; clang and GCC -O0 trees, tailcall and extconst scripts in every mode; spec3 132 files 51,284/51,284 and spec2 52,893/52,893 optimized and --plain, --strict-text --strict-swaps, in all six trees; every mode's digest equal (spec2 eb48a03ae5d0b094, canon 89ef23981d16b0e7; spec3 d74b7b6b2cdffa58, canon 3fae90725277fe77); G-oom; static gates; matrix 36/36, spec2 digest `b4eb7053...`, spec3 `daf4e160...`; smoke 11 targets, 300 s each, clean (the rows above). G-perf FAIL: §10.3 against master, vm 1.094x (clang) and 1.064x (GCC); M5's targets hold (clang speed rerun at lower load, vm 1.20x) |
| M6 gate round 0 (c68e3da) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36, digests as on the Mac (the VM was started by the user mid-gate). At 1e3df01: ASan+UBSan GCC 3382/3382, clang 3387/3387, spec2 and spec3 both ways; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (22.7k-23.0k random stops, 0 reports) and api (814 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59 |
| M6 gate round 0 (c68e3da) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3414/3414 Debug and Release; digests as on the Mac |
| M6 gate round 0 (1e3df01) | biron.local, GCC 16 | matrix 18/18: ctest 3438/3438; digests as on the Mac. G-perf on LP 10: speed 0.71x, slice 1.000x, -O0 worst 3.98x, load 1.84x / 70.6 MB/s, vshare 21.4%; FAIL: fuel mandel 1.140x and 1.141x (best of 61, twice), and A/B against master fib 1.060x, mandel 1.068x |
| M6 gate round 0 (1e3df01) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix: Release 9/9, ctest 3416/3416; Debug ctest 3415/3416 (wast-chunk1/tailcall past 300 s under QEMU; c68e3da gives emulated spec tests 1200 s); digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 optimized and --plain, 0 runtime errors. Native aarch64 ASan+UBSan GCC 15 and clang 21: all but gate-oom/spec2 (timeout at 3000 s on the Pi), spec2 and spec3 both ways clean. GNU-15 x86-64 dispatch 912, spills 285 |
| M6 gate round 0 (1e3df01) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 400,538 checks, api and api-plain 814, selftest 186; modes digest eb48a03ae5d0b094, canon 89ef23981d16b0e7; spec3 modes d74b7b6b2cdffa58, canon 3fae90725277fe77; digests as on the Mac |
| M6 gate round 1 (fe3fe36; glue 9c5d2ee, 276ba83) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3436/3436 (clang), 3426/3426 (GCC); ASan+UBSan 3430/3436 (the six static gates); fuzz tree 3438/3438, fuzz-regress, fuzz-corpus-digest and gate-oom/spec3 included; clang and GCC -O0 trees, tailcall and extconst 59/59; spec3 132 files 51,284/51,284 and spec2 52,893/52,893 optimized and --plain, --strict-text --strict-swaps, in all six trees; every mode's digest equal and as in round 0; static gates at the re-recorded dispatch baselines; matrix 36/36 (at 9c5d2ee); smoke 11 targets, 300 s each, clean (the rows above). G-perf: M5's targets hold (speed 0.84x / 0.86x, fuel 1.007x / 1.000x at r61); FAIL §10.3: GCC hostcall 1.35x master (best of 25), every other 2.0 kernel within 5% |
| M6 gate round 1 (276ba83) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36 (at 9c5d2ee 34/36: gate-dispatch-x64 read the x86-64 object with GNU objdump for aarch64, fixed in 276ba83); digests as on the Mac. At fe3fe36: ASan+UBSan GCC 3386/3386, clang 3391/3391, spec2 and spec3 both ways; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (22.8k-23.1k random stops, 0 reports) and api (814 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59 |
| M6 gate round 1 (9c5d2ee) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3418/3418 Debug and Release; digests as on the Mac |
| M6 gate round 1 (fe3fe36) | biron.local, GCC 16 | matrix 18/18: ctest 3442/3442; digests as on the Mac. G-perf on LP 10 passes: speed 0.70x, fuel 1.013x (worst crc32 1.094x, mandel 1.067x; r61), slice 1.000x, -O0 worst 4.12x, load 1.85x / 68.3 MB/s, vshare 21.2%; A/B against master (best of 15) every kernel within 3.6% (fib 0.990x, mandel 1.007x, sha256 1.036x) |
| M6 gate round 1 (fe3fe36) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix 18/18: ctest 3419/3419 Debug and Release; digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 optimized and --plain, 0 runtime errors. GNU-15 x86-64 dispatch 912, spills 289 |
| M6 gate round 1 (fe3fe36) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 400,580 checks, api and api-plain 814, selftest 186; modes digest eb48a03ae5d0b094, canon 89ef23981d16b0e7; spec3 modes d74b7b6b2cdffa58, canon 3fae90725277fe77; digests as on the Mac |
| M6 gate round 2 (47402f4) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3436/3436 (clang), 3426/3426 (GCC); ASan+UBSan 3430/3436 (the six static gates); fuzz tree 3438/3438, fuzz-regress, fuzz-corpus-digest and gate-oom/spec3 included; clang and GCC -O0 trees, tailcall and extconst 59/59; spec3 132 files 51,284/51,284 and spec2 52,893/52,893 optimized and --plain, --strict-text --strict-swaps, in all six trees; every mode's digest equal (tailcall now 37d02ea9d5a7d7c0); static gates pass, GNU-16 arm64 dispatch 930 re-recorded; matrix 36/36; smoke 11 targets, 300 s each, clean (the rows above). G-perf: speed 0.84x / 0.84x, fuel 1.013x / 1.000x (r61), slice, -O0, load, vshare pass; §10.3 against master: geomean 1.003x / 0.992x (best of 9), GCC hostcall 0.979x (best of 25), bimodal run to run (16 of 40 runs at 0.13-0.14 s, 12 at 0.28-0.29 s; master 0.14-0.22 s) |
| M6 gate round 2 (47402f4) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36; digests as on the Mac. ASan+UBSan GCC 3386/3386, clang 3391/3391, spec2 and spec3 both ways; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (22.8k-23.4k random stops, 0 reports) and api (814 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59 |
| M6 gate round 2 (47402f4) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3418/3418 Debug and Release; digests as on the Mac |
| M6 gate round 2 (47402f4) | biron.local, GCC 16 | unreachable (biron.local did not resolve, 20:37-22:05); its code is round 1's (GCC x86-64 compiles the same source), whose results stand |
| M6 gate round 2 (47402f4) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix 18/18: ctest 3419/3419 Debug and Release; digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 optimized and --plain, 0 runtime errors |
| M6 gate round 2 (47402f4) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 400,580 checks, api and api-plain 814, selftest 186; modes digest eb48a03ae5d0b094, canon 89ef23981d16b0e7; spec3 modes d74b7b6b2cdffa58, canon 3fae90725277fe77; digests as on the Mac |
| M6 review gate (627242d) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3437/3437 (clang), 3428/3428 (GCC); ASan+UBSan 3431/3437 (the six static gates); fuzz tree 3439/3439, fuzz-regress, fuzz-corpus-digest and gate-oom/spec3 included; clang and GCC -O0 3437/3437 and 3428/3428; spec2 52,893/52,893 and spec3 51,284/51,284 (132 of 241 files) optimized and --plain in all eight trees; every mode's digest equal; matrix 36/36, digests as on the other hosts. Smoke below, clean |
| M6 review gate (627242d) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36; digests as on the Mac. ASan+UBSan GCC 3392/3392, clang 3396/3396, spec2 and spec3 both ways; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.5k-23.7k random stops, no reports) and api; -O0 GCC and clang spec2 and spec3 both ways, tailcall/extconst 59/59 |
| M6 review gate (627242d) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | unreachable: the VM was stopped (the user's to start) |
| M6 review gate (627242d) | biron.local, GCC 16 | unreachable (biron.local did not resolve, 02:00-03:21, retried at the end); G-det and G-perf at the final library owed |
| M6 review gate (627242d) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix 18/18: ctest 3425/3425 Debug and Release; digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 optimized and --plain, 0 runtime errors |
| M6 review gate (627242d) | XP laptop, i686 GCC 16 (xpconfig) | unreachable (192.168.1.106 did not answer, retried at the end) |
| M7 gate (feacbc4) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3473/3474 (clang: gate-dispatch-x64, Clang 23's x86-64 spills 978 against 712, memh's), 3465/3465 (GCC); ASan+UBSan 3467/3474 (the six static gates and gate-dispatch-x64); fuzz tree 3475/3476 (gate-dispatch-x64); clang and GCC -O0 likewise; spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files, the 70 M7 files included) optimized and --plain, --strict-text --strict-swaps, in all eight trees; every mode's digest equal (spec2 eb48a03ae5d0b094, canon 89ef23981d16b0e7; spec3 f0b5771626ffa61e, canon d5d6b87b827fd377; wast mem64 4ec9a8e42352e179, multimem e4838217ec0beec6); G-oom; 2.0 load verdicts identical to master's over 22,647 inputs under six 2.0/M6 masks; matrix 34/36 (gate-dispatch-x64), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean after three smith harness fixes (the rows below) |
| M7 gate (feacbc4) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36, digests as on the Mac. At 1892ce9 (library as at feacbc4): ASan+UBSan GCC 3429/3429, clang 3433/3433, spec2 and spec3 both ways, 0 runtime errors; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.3k-23.6k random stops, 0 reports) and api (1061 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59 |
| M7 gate (feacbc4) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3486/3486 Debug and Release; digests as on the Mac |
| M7 gate (feacbc4) | biron.local, GCC 16 | matrix 18/18: ctest 3484/3484 (gate-dispatch pe-x86-64 961/107 natively); digests as on the Mac. G-perf on LP 10: speed 0.71x PASS, slice 0.999x PASS, -O0 worst nbody 3.97x PASS, load 69.5 MB/s PASS; fuel FAIL twice at r61 (worst tailcall 1.102x, then matmul 1.107x; crc32 1.095x); §10.3 FAIL: sieve 1.078x, 1.081x and 1.059x master (best of 15, 25, 15), already 1.127x at the contract |
| M7 gate (feacbc4) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix 18/18: ctest 3462/3462 Debug and Release; digests as on the Mac. UBSan, GCC dynamic (at 1892ce9): spec2 and spec3 both ways, tests/wast mem64 and multimem both ways, api, 0 runtime errors; unit 7 failures (v128 checks assuming little-endian slots), fixed in feacbc4: 402,198/0 |
| M7 gate (feacbc4) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,199/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| M7 gate round 1 (df28ef4) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3474/3474 (clang; gate-dispatch-x64 passes, Clang 23 x86-64 spills 766 after m7-fix-memh-r1), 3465/3465 (GCC); ASan+UBSan 3468/3474 (the six static gates, instrumented); fuzz tree 3476/3476; clang and GCC -O0 3474/3474 and 3465/3465; spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files) optimized and --plain, --strict-text --strict-swaps, in all eight trees; every mode's digest equal and unchanged (spec2 eb48a03ae5d0b094, canon 89ef23981d16b0e7; spec3 f0b5771626ffa61e, canon d5d6b87b827fd377); G-oom; 2.0 load verdicts identical to master's over 22,647 inputs under six masks; matrix 36/36 (ctest 3495 clang, 3486 GCC), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean (the rows below). G-perf at niceness 0, load 1.3-3.2: M5 speed (clang 0.84x, GCC 0.88x), slice, -O0, load, vshare PASS; fuel clang PASS (hostcall 1.087x), GCC FAIL (matmul 1.129x); §10.3 best of 25 against master: clang PASS (vm 1.043x, median 1.041x), GCC FAIL (matmul 1.168x, vm 1.067x) |
| M7 gate round 1 (df28ef4) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36 (ctest 3460 GCC, 3469 clang), digests as on the Mac. ASan+UBSan GCC 3429/3429, clang 3433/3433, spec2 and spec3 both ways, 0 runtime errors; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.3k-23.6k random stops, 0 reports) and api (1061 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59 |
| M7 gate round 1 (df28ef4) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3460/3460 Debug and Release; digests as on the Mac |
| M7 gate round 1 (df28ef4) | biron.local, GCC 16 | matrix 18/18: ctest 3484/3484; digests as on the Mac. G-perf on LP 10: speed 0.70x, slice 1.007x, -O0 worst nbody 4.00x, load 64.1 MB/s PASS; fuel FAIL at r61 (matmul 1.120x); §10.3 best of 25 (master 20, one round lost to a busy remote dir) FAIL: sieve 1.066x (median 1.047x), hostcall 1.073x, sha256 1.049x (median 1.036x) |
| M7 gate round 1 (df28ef4) | rat.local: ppc32 big-endian, GCC 15, static, QEMU | matrix 18/18: ctest 3462/3462 Debug and Release; digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 both ways, tests/wast mem64 and multimem both ways, unit 402,198/0, api 1061, 0 runtime errors |
| M7 gate round 1 (df28ef4) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,198/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| M7 gate round 2 (0fa8334) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3474/3474 (clang), 3465/3465 (GCC); ASan+UBSan 3468/3474 (the six static gates, instrumented); fuzz tree 3476/3476; clang and GCC -O0 3474/3474 and 3465/3465; spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files) optimized and --plain, --strict-text --strict-swaps, in all eight trees; digests unchanged; G-oom; 2.0 load verdicts identical to master's over 22,647 inputs under six masks; matrix 36/36 (ctest 3495 clang, 3486 GCC), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean (the rows below). G-perf at niceness 0, load 5.4-13.5 (other sessions): M5 speed (clang 0.84x, GCC 0.88x), slice, -O0, load, vshare PASS; fuel FAIL with clang (hostcall 1.110x) and GCC (vm 1.101x, geomean 1.031x); §10.3 best of 25 against master FAIL: GCC matmul 1.196x, hostcall 1.122x, vm 1.106x; clang hostcall 1.058x (median 1.079x) |
| M7 gate round 2 (0fa8334) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36 (ctest 3460 GCC, 3469 clang), digests as on the Mac. ASan+UBSan GCC 3429/3429, clang 3433/3433, spec2 and spec3 both ways, 0 runtime errors; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.2k-24.6k random stops, 0 reports) and api (1061 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59. ppc32 UBSan unit 402,198/0 and api 1061, 0 runtime errors (cross GCC 15, qemu-ppc; moved off rat, see rat's row) |
| M7 gate round 2 (0fa8334) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3460/3460 Debug and Release; digests as on the Mac |
| M7 gate round 2 (0fa8334) | biron.local, GCC 16 | matrix 18/18: ctest 3484/3484; digests as on the Mac. G-perf on LP 10: speed 0.71x, slice 1.000x, -O0 worst nbody 3.96x, load 69.6 MB/s PASS; fuel FAIL at r61 (tailcall 1.125x, matmul 1.101x); §10.3 best of 25 FAIL: sieve 1.078x (median 1.078x); hostcall 1.049x, sha256 1.043x |
| M7 gate round 2 (0fa8334) | rat.local: ppc32 big-endian, GCC 15, QEMU | UBSan, GCC dynamic, on rat: spec2 and spec3 both ways, tests/wast mem64 and multimem both ways, 0 runtime errors; the unit and api steps and the rat-profile matrix were stopped on rat by another session ("moved off rat.local at the user request") and ran on the Ubuntu VM under qemu-ppc instead: matrix 18/18 (ctest 3437/3437 Debug and Release), digests as on the Mac |
| M7 gate round 2 (0fa8334) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,198/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| M7 gate round 3 (8869e49) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3474/3474 (clang), 3465/3465 (GCC); ASan+UBSan 3468/3474 (the six static gates, instrumented); fuzz tree 3476/3476; clang and GCC -O0 3474/3474 and 3465/3465; spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files) optimized and --plain, --strict-text --strict-swaps, in all eight trees; digests unchanged; G-oom; 2.0 load verdicts identical to master's over 22,647 inputs under six masks; matrix 36/36 (ctest 3495 clang, 3486 GCC), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean (the rows below). G-perf at niceness 0, load 1.2-2.2 (4.2 at the first speed run): M5 speed (clang 0.84x, GCC 0.88x), fuel r61 (clang 1.013x, worst fib 1.054x; GCC 1.024x, worst fib 1.079x), slice, -O0, load, vshare PASS; §10.3 best of 25 against master: clang PASS (vm 1.044x, hostcall 0.975x), GCC FAIL (matmul 1.104x, median 1.136x; vm 1.080x) |
| M7 gate round 3 (8869e49) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36 (ctest 3460 GCC, 3469 clang), digests as on the Mac. ASan+UBSan GCC 3429/3429, clang 3433/3433, spec2 and spec3 both ways, 0 runtime errors; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.2k-23.4k random stops, 0 reports) and api (1061 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59 |
| M7 gate round 3 (8869e49) | Ubuntu VM `ppc` row: ppc32 big-endian, GCC 15 cross, qemu-ppc | matrix 18/18 (ctest 3437/3437 Debug and Release), digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 both ways, tests/wast mem64 and multimem both ways, unit 402,200/0, api 1061, 0 runtime errors (rat.local retired) |
| M7 gate round 3 (8869e49) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3460/3460 Debug and Release; digests as on the Mac |
| M7 gate round 3 (8869e49) | biron.local, GCC 16 | matrix 18/18: ctest 3484/3484; digests as on the Mac. G-perf on LP 10: speed 0.71x, fuel r61 1.018x (worst matmul 1.099x), slice 1.001x, -O0 worst nbody 3.97x, load 69.1 MB/s PASS; §10.3 best of 25 FAIL: sieve 1.083x (median 1.083x); sha256 1.043x; hostcall 1.007x |
| M7 gate round 3 (8869e49) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,200/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| M7 gate round 4 (ef5d736) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3474/3474 (clang), 3465/3465 (GCC); ASan+UBSan 3468/3474 (the six static gates, instrumented); fuzz tree 3476/3476; clang and GCC -O0 3474/3474 and 3465/3465; spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files) optimized and --plain, --strict-text --strict-swaps, in all eight trees; digests unchanged; G-oom; 2.0 load verdicts identical to master's over 22,647 inputs under six masks; matrix 36/36 (ctest 3495 clang, 3486 GCC), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean (the rows below). G-perf at niceness 0, load 1.3-2.5 (4.1 at the first speed run): M5 speed (clang 0.83x, GCC 0.88x), fuel r61 (clang 1.016x, worst fib 1.068x; GCC 1.033x FAIL (vm 1.080x), retry 1.030x PASS), slice, -O0, load, vshare PASS; §10.3 best of 25 against master: clang PASS (vm 1.039x), GCC FAIL (matmul 1.120x, vm 1.099x, hostcall 1.099x; master plus 48 dead labels: matmul 1.130x, vm 1.078x, hostcall 1.028x) |
| M7 gate round 4 (ef5d736) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36 (ctest 3460 GCC, 3469 clang), digests as on the Mac. ASan+UBSan GCC 3429/3429, clang 3433/3433, spec2 and spec3 both ways, 0 runtime errors; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.1k-23.3k random stops, 0 reports) and api (1061 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59 |
| M7 gate round 4 (ef5d736) | Ubuntu VM `ppc` row: ppc32 big-endian, GCC 15 cross, qemu-ppc | matrix 18/18 (ctest 3437/3437 Debug and Release), digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 both ways, tests/wast mem64 and multimem both ways, unit 402,200/0, api 1061, 0 runtime errors |
| M7 gate round 4 (ef5d736) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3460/3460 Debug and Release; digests as on the Mac |
| M7 gate round 4 (ef5d736) | biron.local, GCC 16 | matrix 18/18: ctest 3484/3484; digests as on the Mac. G-perf on LP 10 (the M5 targets retried after biron rebooted itself mid-run): speed 0.71x, fuel r61 1.018x (worst matmul 1.100x), slice 1.000x, -O0 worst nbody 3.96x, load 69.3 MB/s PASS; §10.3 best of 25 FAIL: sieve 1.078x (median 1.072x; master plus 48 dead labels 1.122x); sha256 1.045x; hostcall 1.007x |
| M7 gate round 4 (ef5d736) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,200/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| M7 gate round 5 (f049dd0) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3474/3474 (clang), 3465/3465 (GCC); ASan+UBSan 3468/3474 (the six static gates, instrumented); fuzz tree 3476/3476; clang and GCC -O0 3474/3474 and 3465/3465; spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files) optimized and --plain, --strict-text --strict-swaps, in all eight trees; digests unchanged; G-oom; 2.0 load verdicts identical to master's over 22,647 inputs under six masks; matrix 36/36 (ctest 3495 clang, 3486 GCC), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean (the rows below). G-perf at niceness 0, load 1.1-3.0 (3.7 at the first speed run): M5 speed (clang 0.83x, GCC 0.86x), fuel r61 clang 1.014x (worst fib 1.044x) PASS, GCC 1.032x (vm 1.103x) and retry 1.031x FAIL (master 7c4a837 the same way 1.004x), slice, -O0, load, vshare PASS; §10.3 best of 25 against master: clang PASS (vm 1.046x), GCC FAIL (matmul 1.107x, vm 1.078x; master plus 48 dead labels: matmul 1.081x, vm 1.055x) |
| M7 gate round 5 (f049dd0) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36 (ctest 3460 GCC, 3469 clang), digests as on the Mac. ASan+UBSan GCC 3429/3429, clang 3433/3433, spec2 and spec3 both ways, 0 runtime errors; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.2k-23.6k random stops, 0 reports) and api (1061 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59 (clang -O0 rerun after /tmp filled up) |
| M7 gate round 5 (f049dd0) | Ubuntu VM `ppc` row: ppc32 big-endian, GCC 15 cross, qemu-ppc | matrix 18/18 (ctest 3437/3437 Debug and Release), digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 both ways, tests/wast mem64 and multimem both ways, unit 402,200/0, api 1061, 0 runtime errors |
| M7 gate round 5 (f049dd0) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3460/3460 Debug and Release; digests as on the Mac |
| M7 gate round 5 (f049dd0) | biron.local, GCC 16 | matrix 18/18: ctest 3484/3484; digests as on the Mac. G-perf on LP 10: speed 0.71x, fuel r61 1.018x (worst tailcall 1.099x), slice 1.000x, -O0 worst nbody 3.96x, load 69.0 MB/s PASS; §10.3 best of 25 FAIL: sieve 1.078x (median 1.078x; master plus 48 dead labels 1.122x); sha256 1.043x; hostcall 1.000x |
| M7 gate round 5 (f049dd0) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,200/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| M7 gate round 6 (ee977f6) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3474/3474 (clang), 3465/3465 (GCC); ASan+UBSan 3468/3474 (the six static gates, instrumented); fuzz tree 3476/3476; clang and GCC -O0 3474/3474 and 3465/3465; dispatch baselines re-recorded (360819d); spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files) optimized and --plain, --strict-text --strict-swaps, in all eight trees; digests unchanged; G-oom; 2.0 load verdicts identical to master's over 22,647 inputs under six masks; matrix 36/36 (ctest 3495 clang, 3486 GCC), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean (the rows below). G-perf at niceness 0, load 2.2-4.9: M5 speed (clang 0.84x, GCC 0.85x), fuel r61 clang 1.003x (worst fib 1.029x), GCC 1.015x (worst vm 1.090x), slice, -O0, load, vshare PASS; §10.3 best of 25 against master: clang PASS (vm 1.031x, median 1.042x), GCC PASS (vm 1.035x, median 1.075x; master plus 48 dead labels: matmul 1.165x, vm 1.107x) |
| M7 gate round 6 (ee977f6) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36 (ctest 3460 GCC, 3469 clang), digests as on the Mac. ASan+UBSan GCC 3429/3429, clang 3433/3433, spec2 and spec3 both ways, 0 runtime errors; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.3k-23.7k random stops, 0 reports) and api (1061 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59; GNU-15 x86-64 dispatch baseline 911/288 (x86_64-linux-gnu-g++ 15.2) |
| M7 gate round 6 (ee977f6) | Ubuntu VM `ppc` row: ppc32 big-endian, GCC 15 cross, qemu-ppc | matrix 18/18 (ctest 3437/3437 Debug and Release), digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 both ways, tests/wast mem64 and multimem both ways, unit 402,200/0, api 1061, 0 runtime errors |
| M7 gate round 6 (ee977f6) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3460/3460 Debug and Release; digests as on the Mac |
| M7 gate round 6 (ee977f6) | biron.local, GCC 16 | matrix 18/18: ctest 3484/3484; digests as on the Mac. G-perf on LP 10: speed 0.72x, slice 1.000x, -O0 worst nbody 3.92x, load 69.2 MB/s PASS; fuel r61 FAIL twice (1.017x, matmul 1.118x and 1.117x, sha256 1.104x; master 7c4a837 the same way 1.014x PASS, matmul 1.033x); §10.3 best of 25 FAIL: fib 1.059x, sha256 1.119x, nbody 1.061x (medians the same; master plus 48 dead labels: fib 1.050x, nbody 1.069x, sieve 1.125x) |
| M7 gate round 6 (ee977f6) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,200/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| M7 gate round 7 (a89d833) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3474/3474 (clang), 3465/3465 (GCC); ASan+UBSan 3468/3474 (the six static gates, instrumented); fuzz tree 3476/3476; clang and GCC -O0 3474/3474 and 3465/3465; dispatch baselines all exact; spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files) optimized and --plain, --strict-text --strict-swaps, in all eight trees; digests unchanged; G-oom; 2.0 load verdicts identical to master's over 22,647 inputs under six masks; matrix 36/36 (ctest 3495 clang, 3486 GCC), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean (the rows below). G-perf at niceness 0, load 1.2-5.3: M5 speed (clang 0.84x, GCC 0.86x), fuel r61 clang 1.005x (worst fib 1.045x), GCC 1.009x (worst hostcall 1.081x), slice, -O0, load, vshare PASS; §10.3 best of 25 against master: clang PASS (vm 1.027x), GCC FAIL twice (vm 1.081x, median 1.083x, fib 1.062x; then vm 1.092x, fib 1.051x, with round 6's 0a519cc beside it at vm 1.038x, matmul 1.059x) |
| M7 gate round 7 (a89d833) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36 (ctest 3460 GCC, 3469 clang), digests as on the Mac. ASan+UBSan GCC 3429/3429, clang 3433/3433, spec2 and spec3 both ways, 0 runtime errors; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.5k-23.8k random stops, 0 reports) and api (1061 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59; GNU-15 x86-64 dispatch 911/288, its baseline |
| M7 gate round 7 (a89d833) | Ubuntu VM `ppc` row: ppc32 big-endian, GCC 15 cross, qemu-ppc | matrix 18/18 (ctest 3437/3437 Debug and Release), digests as on the Mac. UBSan, GCC dynamic: spec2 and spec3 both ways, tests/wast mem64 and multimem both ways, unit 402,200/0, api 1061, 0 runtime errors |
| M7 gate round 7 (a89d833) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3460/3460 Debug and Release; digests as on the Mac |
| M7 gate round 7 (a89d833) | biron.local, GCC 16 | matrix 18/18: ctest 3484/3484; digests as on the Mac. G-perf on LP 10 (a game running there, CPU 20-62% at times): speed 0.71x, slice 0.995x, -O0 worst nbody 3.995x, load 67.0 MB/s PASS; §10.3 best of 25 PASS (geomean 1.000x, worst sieve 1.032x); fuel r61 FAIL twice (1.031x, sha256 1.124x, matmul 1.123x; 1.037x, sha256 1.133x; master 7c4a837 the same way 1.012x and 1.014x PASS) |
| M7 gate round 7 (a89d833) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,200/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| M7 gate round 8 (9ab6efe) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3474/3474 (clang), 3465/3465 (GCC); ASan+UBSan 3468/3474 (the six static gates, instrumented); fuzz tree 3476/3476; clang and GCC -O0 3474/3474 and 3465/3465; dispatch baselines all exact; spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files) optimized and --plain, --strict-text --strict-swaps, in all eight trees; digests unchanged; G-oom; 2.0 load verdicts identical to master's over 22,647 inputs under six masks; matrix 36/36 (ctest 3495 clang, 3486 GCC), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean (the rows below). G-perf at niceness 0, load 1.1-4.9: M5 speed (clang 0.84x, GCC 0.85x), fuel r61 clang 1.009x PASS, GCC FAIL 1.016x (vm 1.103x) then PASS 1.018x and 1.007x (vm 1.083x, 1.085x; master 1.002x), slice, -O0, load, vshare PASS; §10.3 best of 25 against master: clang PASS (vm 1.026x), GCC FAIL then PASS (vm 1.075x, median 1.068x; then geomean 1.003x, vm 1.014x) |
| M7 gate round 8 (9ab6efe) | Ubuntu VM (and its `ppc` row), Windows 11 ARM64 VM | not run: both VMs stopped at the start and at the end (utmctl); sanitizer rows, ppc32 UBSan and the ubuntu, ppc and win matrix rows owed |
| M7 gate round 8 (9ab6efe) | biron.local, GCC 16 | matrix 18/18: ctest 3484/3484; digests as on the Mac. G-perf on LP 10 (idle, CPU 0-2%): speed 0.71x, slice 0.999x, -O0 worst nbody 3.95x, load 69.2 MB/s PASS; §10.3 best of 25 PASS (geomean 0.999x, worst nbody 1.022x); fuel r61 FAIL (1.029x, sha256 1.118x, matmul 1.115x; master 7c4a837 the same way 1.014x PASS; fuel builds equal, m7's nofuel build faster) |
| M7 gate round 8 (9ab6efe) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,200/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| M7 rules R1/R2 re-judge (460812d) | Mac, clang 23 and GCC 16 | perf only, niceness 0, against master 7c4a837 (bench/run.py --cost master): §10.3 GCC three sessions best of 25, load 1.4-3.8: vm 1.041x, 1.078x, 1.000x, every other kernel within 3.2%: R1 PASS (a fourth session, the R2 run: vm 1.075x); clang one session, load 1.9-2.4: PASS (geomean 1.002x, worst simd 1.026x); M5 fuel r61: GCC PASS 1.010x (worst vm 1.088x), clang PASS 1.000x (worst fib 1.046x) |
| M7 rules R1/R2 re-judge (460812d) | biron.local, GCC 16 | perf only, LP 10, idle (0-6% but one 87% and one 29% sample at session starts): §10.3 three sessions best of 25 PASS each (worst nbody 1.024x, 1.014x, 1.020x): R1 PASS; M5 fuel r61 FAIL 1.026x (sha256 1.116x, matmul 1.111x); R2 in the same session, best of 25 against master's fuel build: FAIL, nbody 1.025x (sha256 1.003x, matmul 1.003x, crc32 1.002x, geomean 0.999x) |
| M7 gate round 9 (7704a2d; docs ae3b9cc) | Mac, clang 23 and GCC 16 | Debug and Release, 0 warnings: ctest 3475/3475 (clang), 3466/3466 (GCC); ASan+UBSan 3469/3475 (the six static gates, instrumented); fuzz tree 3477/3477 (fuzz-regress, fuzz-regress-m7, fuzz-corpus-digest with MINUSES); clang and GCC -O0 3475/3475 and 3466/3466; dispatch baselines all exact; spec2 52,893/52,893 and spec3 61,094/61,094 (202 of 241 files) optimized and --plain, --strict-text --strict-swaps, in all eight trees; digests unchanged; G-oom; 2.0 load verdicts identical to master's over 26,952 inputs (all of fuzz/corpus and fuzz/regress) under six masks; matrix 36/36 (ctest 3496 clang, 3487 GCC), spec2 digest b4eb7053..., spec3 6a7d84c5...; smoke 11 targets, 300 s each, clean (the rows below). G-perf at niceness 0, load 1.2-4.4: M5 speed (clang 0.84x, GCC 0.85x), fuel r61 clang 1.007x (worst fib 1.042x), GCC 1.014x (worst vm 1.093x), slice, -O0, load, vshare PASS; §10.3 best of 25 against master 7c4a837 (bench/run.py --cost master): clang PASS (geomean 0.996x, vm 1.022x); GCC three sessions vm 1.028x, 1.067x, 1.021x, the rest within 2.5%: R1 PASS |
| M7 gate round 9 (7704a2d) | Ubuntu VM, GCC 15 and clang 21 | matrix 36/36 (ctest 3461 GCC, 3470 clang), digests as on the Mac. ASan+UBSan GCC 3430/3430, clang 3434/3434, spec2 and spec3 both ways, 0 runtime errors; MSan Release unit, api, api-plain, interrupt, spec2 and spec3 both ways; TSan interrupt x5 (23.2k-23.4k random stops, 0 reports) and api (1061 checks); -O0 GCC and clang, spec2 and spec3 both ways, tailcall and extconst 59/59; GNU-15 x86-64 dispatch 911/288 with x86-64 GCC's new MEMXLATE 2 placement, its baseline |
| M7 gate round 9 (7704a2d) | Ubuntu VM `ppc` row: ppc32 big-endian, GCC 15 cross, qemu-ppc | matrix 18/18 (ctest 3438/3438 Debug and Release), digests as on the Mac. UBSan, GCC dynamic, in /tmp: spec2 and spec3 both ways, tests/wast mem64 and multimem both ways, unit 402,217/0, api 1061, 0 runtime errors |
| M7 gate round 9 (7704a2d) | Windows 11 ARM64 VM, x86-64 w64devkit GCC 16 (emulated) | matrix 18/18: ctest 3461/3461 Debug and Release; digests as on the Mac |
| M7 gate round 9 (7704a2d) | biron.local, GCC 16 | matrix 18/18: ctest 3485/3485; digests as on the Mac. G-perf on LP 10 (CPU 0-14%): speed 0.70x, slice 1.000x, -O0 worst nbody 4.05x, load 69.7 MB/s PASS; §10.3 three sessions best of 25 against master, each PASS, R1 PASS (nbody 1.010x-1.011x, sha256 0.928x); fuel r61 FAIL (geomean 1.017x, crc32 1.102x); R2 in the same session: PASS in the run after it (worst tailcall 1.0199x) and the third (tailcall 1.015x), FAIL in the run before it on tailcall alone (1.034x) |
| M7 gate round 9 (7704a2d) | XP laptop, i686 GCC 16 (xpconfig) | matrix 26/26, the full profile: unit 402,217/0, api and api-plain 1061/1061, modes digest eb48a03ae5d0b094 / canon 89ef23981d16b0e7, spec3 modes f0b5771626ffa61e / d5d6b87b827fd377; digests as on the Mac |
| 2026-12-09 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.08 | 1570267 | cov 3112, ft 12399, corpus 2241 | none |
| 2026-12-09 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.08 | 3345247 | cov 786, ft 4330, corpus 724 | none |
| 2026-12-09 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.08 | 4651436 | cov 3180, ft 15052, corpus 2659 | none |
| 2026-12-09 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.09 | 168150 | cov 6258, ft 31583, corpus 6543 | none |
| 2026-12-09 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.09 | 45263 | cov 6185, ft 31619, corpus 3946 | none |
| 2026-12-09 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.08 | 73017 | cov 6381, ft 32296, corpus 4543 | none |
| 2026-12-09 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.09 | 38179 | cov 4212, ft 21408, corpus 1912 | none |
| 2026-12-09 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.09 | 88086 | cov 7246, ft 40563, corpus 5774 | none |
| 2026-12-09 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.09 | 106897 | cov 6236, ft 35382, corpus 5033 | none |
| 2026-12-09 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.08 | 68331 | cov 6188, ft 33965, corpus 4854 | none |
| 2026-12-09 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 627242d6, exit 0, 1 rounds, M6 review gate smoke (tail calls and extended constants generated) | 0.09 | 15779 | cov 6380, ft 29985, corpus 2446 | none |
| 2026-12-09 | fuzz_run, fuzz_diff, fuzz_oom | M7 gate first smoke (9f5c4d6), Darwin arm64, clang++ 23 libFuzzer ASan+UBSan, -fork=1, 300 s each | about 0.5 | not recorded | not recorded | 3 smith harness faults, the first M7 runs against swashm: MAXEXPORTS without M7 memory exports (fuzz_run), big memory maxes under config.diff (fuzz_diff against wabt), the OOM retry passing memory imports as functions (fuzz_oom); fixed in 9ebfce3, inputs in fuzz/regress (m7-*), with smith's fuzz_stack candidate for MAXIMPORTS |
| 2026-12-09 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated) | 0.08 | 1388918 | cov 3223, ft 13304, corpus 2387 | none |
| 2026-12-09 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated) | 0.08 | 2870162 | cov 781, ft 4218, corpus 691 | none |
| 2026-12-09 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated) | 0.08 | 5041762 | cov 3239, ft 15255, corpus 2571 | none |
| 2026-12-09 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated) | 0.09 | 272106 | cov 6611, ft 33696, corpus 7433 | none |
| 2026-12-09 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated) | 0.09 | 45350 | cov 6749, ft 34323, corpus 4423 | none |
| 2026-12-09 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated) | 0.08 | 73137 | cov 7009, ft 35784, corpus 5239 | none |
| 2026-12-09 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated) | 0.09 | 17858 | cov 4573, ft 22019, corpus 1494 | none |
| 2026-12-09 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated) | 0.09 | 87299 | cov 7826, ft 43077, corpus 6221 | none |
| 2026-12-09 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 104943 | cov 6329, ft 37171, corpus 5382 | none |
| 2026-12-09 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated) | 0.09 | 59886 | cov 6739, ft 36189, corpus 5125 | none |
| 2026-12-09 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, feacbc4c, exit 0, 1 rounds, M7 gate smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 14768 | cov 6296, ft 29703, corpus 2309 | none |
| 2026-12-09 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated) | 0.08 | 1415456 | cov 3217, ft 13232, corpus 2405 | none |
| 2026-12-09 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated) | 0.08 | 2344398 | cov 777, ft 4141, corpus 642 | none |
| 2026-12-09 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated) | 0.08 | 4307272 | cov 3236, ft 15211, corpus 2547 | none |
| 2026-12-09 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated) | 0.09 | 211671 | cov 6551, ft 33087, corpus 7068 | none |
| 2026-12-09 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated) | 0.09 | 44350 | cov 6818, ft 34485, corpus 4323 | none |
| 2026-12-09 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated) | 0.08 | 68061 | cov 7051, ft 36559, corpus 5318 | none |
| 2026-12-09 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated) | 0.09 | 23753 | cov 4604, ft 22592, corpus 1802 | none |
| 2026-12-09 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated) | 0.09 | 87533 | cov 7824, ft 43045, corpus 6202 | none |
| 2026-12-09 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 73599 | cov 6341, ft 36658, corpus 4969 | none |
| 2026-12-09 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated) | 0.09 | 57373 | cov 6733, ft 36573, corpus 5131 | none |
| 2026-12-09 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, df28ef4a, exit 0, 1 rounds, M7 gate round 1 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 14951 | cov 6491, ft 30820, corpus 2472 | none |
| 2026-12-09 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated) | 0.08 | 1272522 | cov 3223, ft 13636, corpus 2358 | none |
| 2026-12-09 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated) | 0.08 | 2162576 | cov 770, ft 4126, corpus 673 | none |
| 2026-12-09 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated) | 0.08 | 7597212 | cov 3242, ft 15082, corpus 2626 | none |
| 2026-12-09 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated) | 0.09 | 254808 | cov 6590, ft 33557, corpus 7460 | none |
| 2026-12-09 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated) | 0.09 | 42877 | cov 6692, ft 33446, corpus 4034 | none |
| 2026-12-09 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated) | 0.08 | 66830 | cov 7025, ft 34868, corpus 4986 | none |
| 2026-12-09 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated) | 0.09 | 28102 | cov 4592, ft 22531, corpus 1841 | none |
| 2026-12-09 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated) | 0.09 | 84630 | cov 7825, ft 42827, corpus 6146 | none |
| 2026-12-09 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 95663 | cov 6343, ft 36591, corpus 5116 | none |
| 2026-12-09 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated) | 0.09 | 55573 | cov 6719, ft 35621, corpus 4983 | none |
| 2026-12-09 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 0fa8334f, exit 0, 1 rounds, M7 gate round 2 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 14589 | cov 6427, ft 29927, corpus 2348 | none |
| 2026-12-10 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated) | 0.08 | 1367475 | cov 3229, ft 13534, corpus 2488 | none |
| 2026-12-10 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated) | 0.08 | 3093389 | cov 785, ft 4291, corpus 743 | none |
| 2026-12-10 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated) | 0.08 | 7118104 | cov 3234, ft 15460, corpus 2829 | none |
| 2026-12-10 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated) | 0.09 | 258612 | cov 6583, ft 33653, corpus 7458 | none |
| 2026-12-10 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated) | 0.09 | 43355 | cov 6707, ft 34223, corpus 4130 | none |
| 2026-12-10 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated) | 0.08 | 68555 | cov 7004, ft 35660, corpus 5237 | none |
| 2026-12-10 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated) | 0.09 | 19184 | cov 4576, ft 22172, corpus 1545 | none |
| 2026-12-10 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated) | 0.09 | 82351 | cov 7827, ft 43260, corpus 6240 | none |
| 2026-12-10 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 93805 | cov 6335, ft 36777, corpus 5266 | none |
| 2026-12-10 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated) | 0.09 | 60379 | cov 6727, ft 35727, corpus 5169 | none |
| 2026-12-10 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 8869e499, exit 0, 1 rounds, M7 gate round 3 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 13210 | cov 6377, ft 29842, corpus 2254 | none |
| 2026-12-10 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated) | 0.08 | 1595318 | cov 3209, ft 13156, corpus 2402 | none |
| 2026-12-10 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated) | 0.08 | 3306985 | cov 780, ft 4220, corpus 707 | none |
| 2026-12-10 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated) | 0.08 | 7905639 | cov 3238, ft 15397, corpus 2850 | none |
| 2026-12-10 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated) | 0.09 | 242331 | cov 6580, ft 33288, corpus 7408 | none |
| 2026-12-10 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated) | 0.09 | 47807 | cov 6742, ft 33422, corpus 4066 | none |
| 2026-12-10 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated) | 0.08 | 72683 | cov 6973, ft 34738, corpus 4917 | none |
| 2026-12-10 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated) | 0.09 | 11947 | cov 4579, ft 22321, corpus 1483 | none |
| 2026-12-10 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated) | 0.09 | 86319 | cov 7820, ft 43139, corpus 6224 | none |
| 2026-12-10 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 100171 | cov 6339, ft 36715, corpus 5354 | none |
| 2026-12-10 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated) | 0.09 | 57102 | cov 6731, ft 36128, corpus 5132 | none |
| 2026-12-10 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ef5d736c, exit 0, 1 rounds, M7 gate round 4 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 15457 | cov 6459, ft 30192, corpus 2437 | none |
| 2026-12-10 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated) | 0.08 | 1481820 | cov 3217, ft 13394, corpus 2473 | none |
| 2026-12-10 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated) | 0.08 | 2546856 | cov 795, ft 4278, corpus 694 | none |
| 2026-12-10 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated) | 0.08 | 5757570 | cov 3243, ft 15338, corpus 2664 | none |
| 2026-12-10 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated) | 0.09 | 224197 | cov 6580, ft 33148, corpus 7100 | none |
| 2026-12-10 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated) | 0.09 | 40887 | cov 6787, ft 34052, corpus 4183 | none |
| 2026-12-10 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated) | 0.08 | 70005 | cov 6990, ft 35886, corpus 5282 | none |
| 2026-12-10 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated) | 0.09 | 28621 | cov 4584, ft 22909, corpus 1926 | none |
| 2026-12-10 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated) | 0.09 | 85151 | cov 7821, ft 43253, corpus 6275 | none |
| 2026-12-10 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 94633 | cov 6330, ft 37274, corpus 5362 | none |
| 2026-12-10 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated) | 0.09 | 57885 | cov 6688, ft 35324, corpus 5012 | none |
| 2026-12-10 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, f049dd01, exit 0, 1 rounds, M7 gate round 5 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 14851 | cov 6455, ft 30330, corpus 2363 | none |
| 2026-12-10 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated) | 0.08 | 1325601 | cov 3221, ft 13423, corpus 2404 | none |
| 2026-12-10 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated) | 0.08 | 3222148 | cov 802, ft 4310, corpus 742 | none |
| 2026-12-10 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated) | 0.08 | 7579893 | cov 3245, ft 15481, corpus 2868 | none |
| 2026-12-10 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated) | 0.09 | 220255 | cov 6599, ft 33534, corpus 7297 | none |
| 2026-12-10 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated) | 0.09 | 43337 | cov 6742, ft 34600, corpus 3999 | none |
| 2026-12-10 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated) | 0.08 | 72036 | cov 6979, ft 34670, corpus 4794 | none |
| 2026-12-10 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated) | 0.09 | 17675 | cov 4575, ft 22634, corpus 1694 | none |
| 2026-12-10 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 2 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated) | 0.09 | 69070 | cov 7816, ft 43052, corpus 5691 | none |
| 2026-12-10 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 81305 | cov 6320, ft 36085, corpus 4970 | none |
| 2026-12-10 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated) | 0.09 | 59924 | cov 6690, ft 35841, corpus 4840 | none |
| 2026-12-10 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 360819d8, exit 0, 1 rounds, M7 gate round 6 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 13819 | cov 6476, ft 30302, corpus 2334 | none |
| 2026-12-10 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated) | 0.08 | 1451006 | cov 3232, ft 13395, corpus 2433 | none |
| 2026-12-10 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated) | 0.08 | 2369209 | cov 765, ft 4104, corpus 658 | none |
| 2026-12-10 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated) | 0.08 | 7174423 | cov 3245, ft 15403, corpus 2747 | none |
| 2026-12-10 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated) | 0.09 | 244406 | cov 6618, ft 33708, corpus 7360 | none |
| 2026-12-10 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated) | 0.09 | 46618 | cov 6738, ft 34335, corpus 4328 | none |
| 2026-12-10 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated) | 0.08 | 75335 | cov 6940, ft 34641, corpus 4846 | none |
| 2026-12-10 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated) | 0.09 | 23359 | cov 4592, ft 22720, corpus 1813 | none |
| 2026-12-10 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated) | 0.09 | 88102 | cov 7819, ft 43329, corpus 6226 | none |
| 2026-12-10 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 99787 | cov 6316, ft 37144, corpus 5296 | none |
| 2026-12-10 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated) | 0.09 | 57888 | cov 6708, ft 35990, corpus 4889 | none |
| 2026-12-10 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, a89d833b, exit 0, 1 rounds, M7 gate round 7 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 15991 | cov 6473, ft 30425, corpus 2463 | none |
| 2026-12-10 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated) | 0.08 | 1377915 | cov 3223, ft 13379, corpus 2397 | none |
| 2026-12-10 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated) | 0.08 | 2813803 | cov 797, ft 4306, corpus 731 | none |
| 2026-12-10 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated) | 0.08 | 7605338 | cov 3237, ft 15446, corpus 2778 | none |
| 2026-12-10 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated) | 0.09 | 219259 | cov 6610, ft 33615, corpus 7266 | none |
| 2026-12-10 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated) | 0.09 | 46580 | cov 6697, ft 32727, corpus 3908 | none |
| 2026-12-10 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated) | 0.08 | 72354 | cov 6997, ft 35816, corpus 5174 | none |
| 2026-12-10 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated) | 0.09 | 46371 | cov 4602, ft 23594, corpus 2205 | none |
| 2026-12-10 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated) | 0.09 | 89162 | cov 7796, ft 43331, corpus 6167 | none |
| 2026-12-10 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 101062 | cov 6329, ft 36355, corpus 5184 | none |
| 2026-12-10 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated) | 0.09 | 55665 | cov 6711, ft 36233, corpus 4901 | none |
| 2026-12-10 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, 9ab6efec, exit 0, 1 rounds, M7 gate round 8 smoke (multi-memory and memory64 generated by the other targets; this one ran with M7 off, its config.features lacking SMITH_M7 until m7-fix-smith-r9) | 0.09 | 16081 | cov 6529, ft 30573, corpus 2511 | none |
| 2026-12-10 | fuzz_chaos | M7 fix smith r9 smoke (afa59b50 plus m7-fix-smith-r9: config.features SMITH_M6\|SMITH_M7, multi-memory and memory64 generated), Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, memxop counters (scratch only), 600 s, nice 19, seeds corpus and regress | 0.17 | 150434 | cov 6917, ft 41572, corpus 7030; memxop 2.08M calls, CALLI64 2619 (364 with an index of 2^32 or more), TCALLI64 399 | none |
| 2026-12-10 | fuzz_api | M7 fix smith r9 smoke (afa59b50 plus m7-fix-smith-r9: config.features with SMITH_M7, Q's linker defines imported memories, P in its own PREGION), as above, 600 s | 0.17 | 28302 | cov 7112, ft 33926, corpus 3491; memxop 42.9k calls, CALLI64 116, TCALLI64 8 | none |
| 2026-12-11 | fuzz_load | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.08 | 1420963 | cov 3272, ft 13390, corpus 2428 | none |
| 2026-12-11 | fuzz_json | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.08 | 2289770 | cov 784, ft 4175, corpus 663 | none |
| 2026-12-11 | fuzz_validdiff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.08 | 4924321 | cov 3238, ft 15252, corpus 2633 | none |
| 2026-12-11 | fuzz_verify | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.09 | 201758 | cov 6742, ft 34066, corpus 7243 | none |
| 2026-12-11 | fuzz_run | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.09 | 40248 | cov 6772, ft 34497, corpus 4009 | none |
| 2026-12-11 | fuzz_resume | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.08 | 64997 | cov 7003, ft 35927, corpus 4955 | none |
| 2026-12-11 | fuzz_stack | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.09 | 15065 | cov 4620, ft 23158, corpus 1578 | none |
| 2026-12-11 | fuzz_oom | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.09 | 82830 | cov 7842, ft 44119, corpus 6386 | none |
| 2026-12-11 | fuzz_chaos | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.09 | 93690 | cov 6868, ft 40648, corpus 6112 | none |
| 2026-12-11 | fuzz_diff | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.09 | 49613 | cov 6721, ft 36844, corpus 4921 | none |
| 2026-12-11 | fuzz_api | Darwin arm64, clang++ 23 libFuzzer -O1 ASan+UBSan, -fork=1, nice 19, ae3b9cc4, exit 0, 1 rounds, M7 gate round 9 smoke (multi-memory and memory64 generated, fuzz_api and fuzz_chaos included) | 0.08 | 12022 | cov 6932, ft 32209, corpus 2669 | none |
