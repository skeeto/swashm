;; create.wat: swashm-wasi --dap's test program for a read-only mount: it
;; creates a file in the first preopened directory, and exits with the errno
(module
  (import "wasi_snapshot_preview1" "path_open"
    (func $open (param i32 i32 i32 i32 i32 i64 i64 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32)))
  (memory (export "memory") 1)
  (data (i32.const 8) "new")
  (func (export "_start")
    i32.const 3                     ;; the directory
    i32.const 0
    i32.const 8
    i32.const 3
    i32.const 1                     ;; O_CREAT
    i64.const 0
    i64.const 0
    i32.const 0
    i32.const 0
    call $open
    call $exit))
