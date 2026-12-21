;; echo.wat: swashm-wasi --dap's test program for the guest's stdio: copy
;; stdin to stdout in two writes, the second starting mid-sequence, then
;; write invalid UTF-8 to stderr and exit with 3
(module
  (import "wasi_snapshot_preview1" "fd_read"
    (func $fd_read (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_write"
    (func $fd_write (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32)))
  (memory (export "memory") 1)
  (data (i32.const 64) "caf\c3\a9 \ff\n")

  (func $write (param $fd i32) (param $ptr i32) (param $len i32)
    (i32.store (i32.const 0) (local.get $ptr))
    (i32.store (i32.const 4) (local.get $len))
    (drop (call $fd_write (local.get $fd) (i32.const 0) (i32.const 1)
                          (i32.const 8))))

  (func $_start (export "_start")
    (local $n i32)
    ;; read up to 256 bytes at 1024
    (i32.store (i32.const 0) (i32.const 1024))
    (i32.store (i32.const 4) (i32.const 256))
    (drop (call $fd_read (i32.const 0) (i32.const 0) (i32.const 1)
                         (i32.const 8)))
    (local.set $n (i32.load (i32.const 8)))
    (call $write (i32.const 1) (i32.const 64) (i32.const 4))
    (call $write (i32.const 1) (i32.const 68) (i32.const 4))
    (call $write (i32.const 1) (i32.const 1024) (local.get $n))
    (call $write (i32.const 2) (i32.const 69) (i32.const 3))
    (call $exit (i32.const 3))))
