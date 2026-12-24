;; grow.wat: make a file grow in each way that leaves out bytes, in
;; descriptor 3
;;
;; What nobody writes takes a unit of fuel per 32 bytes: 100 units, 200,
;; 300 and 400, and 1,000 once the file is short again. Any error is a
;; trap, as is a wrong size at the end. A call that runs out of fuel begins
;; anew: wasi-unit has it run out in every place.
(module
  (import "wasi_snapshot_preview1" "path_open"
    (func $open (param i32 i32 i32 i32 i32 i64 i64 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "path_unlink_file"
    (func $unlink (param i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_filestat_set_size"
    (func $setsize (param i32 i64) (result i32)))
  (import "wasi_snapshot_preview1" "fd_allocate"
    (func $allocate (param i32 i64 i64) (result i32)))
  (import "wasi_snapshot_preview1" "fd_pwrite"
    (func $pwrite (param i32 i32 i32 i64 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_write"
    (func $write (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_seek"
    (func $seek (param i32 i64 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_close"
    (func $close (param i32) (result i32)))
  (memory (export "memory") 1)
  (data (i32.const 0) "grown")
  (data (i32.const 16) "\00\00\00\00\01\00\00\00")      ;; the byte at 0

  (func $check (param $errno i32)
    (if (local.get $errno) (then (unreachable))))

  (func (export "_start") (local $fd i32)
    (call $check (call $open (i32.const 3) (i32.const 0) (i32.const 0)
                             (i32.const 5) (i32.const 9)  ;; CREAT, TRUNC
                             (i64.const -1) (i64.const -1) (i32.const 0)
                             (i32.const 24)))
    (local.set $fd (i32.load (i32.const 24)))
    (call $check (call $setsize (local.get $fd) (i64.const 3200)))
    (call $check (call $allocate (local.get $fd) (i64.const 3200)
                                 (i64.const 6400)))
    (call $check (call $pwrite (local.get $fd) (i32.const 16) (i32.const 1)
                               (i64.const 19200) (i32.const 28)))
    (call $check (call $seek (local.get $fd) (i64.const 12800)
                             (i32.const 2) (i32.const 32)))     ;; the end
    (call $check (call $write (local.get $fd) (i32.const 16) (i32.const 1)
                              (i32.const 28)))
    (call $check (call $setsize (local.get $fd) (i64.const 2)))
    (call $check (call $write (local.get $fd) (i32.const 16) (i32.const 1)
                              (i32.const 28)))
    (call $check (call $seek (local.get $fd) (i64.const 0) (i32.const 2)
                             (i32.const 32)))
    (if (i64.ne (i64.load (i32.const 32)) (i64.const 32003))
      (then (unreachable)))
    (call $check (call $close (local.get $fd)))
    (call $check (call $unlink (i32.const 3) (i32.const 0) (i32.const 5)))))
