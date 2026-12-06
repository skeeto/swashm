# swashm fuzzing and host ledger

Owner: the fuzz agent (M4), and until then the lead. Design §9.5, §9.6
and §17.

## Campaigns

One line per campaign: target, configuration, CPU hours, executions,
coverage, findings.

| Date | Target | Configuration | CPU h | Executions | Coverage | Findings |
|---|---|---|---|---|---|---|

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
