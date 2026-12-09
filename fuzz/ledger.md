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
