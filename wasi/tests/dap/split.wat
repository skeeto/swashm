;; split.wat: one write of 65,535 a's and a euro sign, which straddles
;; the 64 KiB of an output event
(module
  (import "wasi_snapshot_preview1" "fd_write"
    (func $fd_write (param i32 i32 i32 i32) (result i32)))
  (memory (export "memory") 2)
  (func (export "_start")
    (memory.fill (i32.const 1024) (i32.const 97) (i32.const 65535))
    (i32.store8 (i32.const 66559) (i32.const 0xe2))
    (i32.store8 (i32.const 66560) (i32.const 0x82))
    (i32.store8 (i32.const 66561) (i32.const 0xac))
    (i32.store (i32.const 0) (i32.const 1024))
    (i32.store (i32.const 4) (i32.const 65538))
    (drop (call $fd_write (i32.const 1) (i32.const 0) (i32.const 1)
                          (i32.const 8)))))
