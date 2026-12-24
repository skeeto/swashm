;; walk.wat: reads from an empty stdin for nearly a slice of fuel, then
;; lists descriptor 3 from cookie 900, which counts the entries before it,
;; a unit each. The first slice ends on the way there, about halfway
(module
  (import "wasi_snapshot_preview1" "fd_read"
    (func $fd_read (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_readdir"
    (func $fd_readdir (param i32 i32 i32 i64 i32) (result i32)))
  (memory (export "memory") 17)
  (func $read (param $len i32)
    (i32.store (i32.const 0) (i32.const 65536))
    (i32.store (i32.const 4) (local.get $len))
    (drop (call $fd_read (i32.const 0) (i32.const 0) (i32.const 1)
                         (i32.const 8))))
  (func (export "_start")
    (local $i i32)
    (loop $again
      (call $read (i32.const 1048576))
      (local.set $i (i32.add (local.get $i) (i32.const 1)))
      (br_if $again (i32.lt_u (local.get $i) (i32.const 127))))
    (call $read (i32.const 935232))
    (if (call $fd_readdir (i32.const 3) (i32.const 64) (i32.const 64)
                          (i64.const 900) (i32.const 8))
      (then unreachable))
    (if (i32.eqz (i32.load (i32.const 8)))
      (then unreachable))))
