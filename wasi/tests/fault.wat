;; fault.wat: WASI calls with arguments out of range or misused, each
;; checked for its errno. Exits with the number of the first mismatch.
;; (wasmtime traps on a bad pointer where swashm-wasi gives EFAULT.)
(module
  (import "wasi_snapshot_preview1" "fd_write"
    (func $fd_write (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_read"
    (func $fd_read (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "path_open"
    (func $path_open (param i32 i32 i32 i32 i32 i64 i64 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "args_get"
    (func $args_get (param i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "random_get"
    (func $random_get (param i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_prestat_dir_name"
    (func $prestat_dir_name (param i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "poll_oneoff"
    (func $poll_oneoff (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "clock_time_get"
    (func $clock_time_get (param i32 i64 i32) (result i32)))
  (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32)))
  (memory (export "memory") 1)
  (data (i32.const 16) "ok\n")
  (data (i32.const 32) "file")

  (func $expect (param $case i32) (param $got i32) (param $want i32)
    (if (i32.ne (local.get $got) (local.get $want))
      (then (call $exit (local.get $case)))))

  (func (export "_start")
    ;; an iovec past the end of memory, one wrapping around, and a
    ;; result pointer past the end
    (i32.store (i32.const 0) (i32.const 65534))
    (i32.store (i32.const 4) (i32.const 4))
    (call $expect (i32.const 1)
      (call $fd_write (i32.const 1) (i32.const 0) (i32.const 1) (i32.const 8))
      (i32.const 21))
    (i32.store (i32.const 0) (i32.const -16))
    (i32.store (i32.const 4) (i32.const 32))
    (call $expect (i32.const 2)
      (call $fd_write (i32.const 1) (i32.const 0) (i32.const 1) (i32.const 8))
      (i32.const 21))
    (call $expect (i32.const 3)
      (call $fd_write (i32.const 1) (i32.const -4) (i32.const 2) (i32.const 8))
      (i32.const 21))
    (i32.store (i32.const 0) (i32.const 16))
    (i32.store (i32.const 4) (i32.const 3))
    (call $expect (i32.const 4)
      (call $fd_write (i32.const 1) (i32.const 0) (i32.const 1) (i32.const 65533))
      (i32.const 21))
    ;; a path past the end, and on a descriptor that isn't open
    (call $expect (i32.const 5)
      (call $path_open (i32.const 3) (i32.const 0) (i32.const 65535)
        (i32.const 2) (i32.const 0) (i64.const 2) (i64.const 0) (i32.const 0)
        (i32.const 8))
      (i32.const 21))
    (call $expect (i32.const 6)
      (call $path_open (i32.const 99) (i32.const 0) (i32.const 32)
        (i32.const 4) (i32.const 0) (i64.const 2) (i64.const 0) (i32.const 0)
        (i32.const 8))
      (i32.const 8))
    ;; flags out of range
    (call $expect (i32.const 7)
      (call $path_open (i32.const 3) (i32.const 0) (i32.const 32)
        (i32.const 4) (i32.const 16) (i64.const 2) (i64.const 0) (i32.const 0)
        (i32.const 8))
      (i32.const 28))
    (call $expect (i32.const 8)
      (call $args_get (i32.const 65534) (i32.const 0))
      (i32.const 21))
    (call $expect (i32.const 9)
      (call $random_get (i32.const 65000) (i32.const 1000))
      (i32.const 21))
    (call $expect (i32.const 10)
      (call $prestat_dir_name (i32.const 3) (i32.const 64) (i32.const 0))
      (i32.const 37))
    (call $expect (i32.const 11)
      (call $poll_oneoff (i32.const 0) (i32.const 64) (i32.const 0) (i32.const 8))
      (i32.const 28))
    (call $expect (i32.const 12)
      (call $clock_time_get (i32.const 9) (i64.const 0) (i32.const 8))
      (i32.const 28))
    (call $expect (i32.const 13)
      (call $fd_read (i32.const 0) (i32.const 0) (i32.const 0) (i32.const 8))
      (i32.const 0))
    ;; and one that works
    (call $expect (i32.const 14)
      (call $fd_write (i32.const 1) (i32.const 0) (i32.const 1) (i32.const 8))
      (i32.const 0))))
