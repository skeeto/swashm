;; stdio.wat: swashm-wasi --dap's test program for what a program may ask
;; of its standard streams, besides reading and writing them, as it may
;; without the debugger. Exits with 0, or the number of the check that
;; failed.
(module
  (import "wasi_snapshot_preview1" "fd_filestat_get"
    (func $stat (param i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_fdstat_get"
    (func $flags (param i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_fdstat_set_flags"
    (func $setflags (param i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "poll_oneoff"
    (func $poll (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32)))
  (memory (export "memory") 1)

  (func $check (param $n i32) (param $got i32) (param $want i32)
    local.get $got
    local.get $want
    i32.ne
    if
      local.get $n
      call $exit
    end)

  (func (export "_start")
    ;; Each stream's status: a character device
    (call $check (i32.const 1) (call $stat (i32.const 0) (i32.const 0))
                 (i32.const 0))
    (call $check (i32.const 2) (call $stat (i32.const 2) (i32.const 0))
                 (i32.const 0))
    (call $check (i32.const 3) (i32.load8_u (i32.const 16)) (i32.const 2))

    ;; NONBLOCK, kept
    (call $check (i32.const 4) (call $setflags (i32.const 0) (i32.const 4))
                 (i32.const 0))
    (call $check (i32.const 5) (call $flags (i32.const 0) (i32.const 0))
                 (i32.const 0))
    (call $check (i32.const 6) (i32.load16_u (i32.const 2)) (i32.const 4))

    ;; Poll: stdin to read, stdout to write and a second's wait. The first
    ;; two are ready at once, in order, and the clock is not
    (i64.store (i32.const 1024) (i64.const 7))
    (i32.store8 (i32.const 1032) (i32.const 1))
    (i32.store (i32.const 1040) (i32.const 0))
    (i64.store (i32.const 1072) (i64.const 8))
    (i32.store8 (i32.const 1080) (i32.const 2))
    (i32.store (i32.const 1088) (i32.const 1))
    (i32.store (i32.const 1136) (i32.const 1))
    (i64.store (i32.const 1144) (i64.const 1000000000))
    (call $check (i32.const 7) (call $poll (i32.const 1024) (i32.const 2048)
                                           (i32.const 3) (i32.const 512))
                 (i32.const 0))
    (call $check (i32.const 8) (i32.load (i32.const 512)) (i32.const 2))
    (call $check (i32.const 9) (i32.load (i32.const 2048)) (i32.const 7))
    (call $check (i32.const 10) (i32.load16_u (i32.const 2056)) (i32.const 0))
    (call $check (i32.const 11) (i32.load8_u (i32.const 2058)) (i32.const 1))
    (call $check (i32.const 12) (i32.load (i32.const 2080)) (i32.const 8))
    (call $check (i32.const 13) (i32.load16_u (i32.const 2088)) (i32.const 0))
    (call $check (i32.const 14) (i32.load8_u (i32.const 2090)) (i32.const 2))))
