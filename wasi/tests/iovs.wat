;; iovs.wat: one fd_write of 131,072 empty iovecs, 1 MiB of them, which are
;; paid for before they are read
(module
  (import "wasi_snapshot_preview1" "fd_write"
    (func $write (param i32 i32 i32 i32) (result i32)))
  (memory (export "memory") 17)
  (func (export "_start")
    (if (call $write (i32.const 1) (i32.const 0) (i32.const 0x20000)
                     (i32.const 0x100000))
      (then (unreachable)))))
