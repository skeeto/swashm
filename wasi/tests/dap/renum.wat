;; renum.wat: stdout and stderr moved by fd_renumber, onto a mount's fd 3
(module
  (import "wasi_snapshot_preview1" "fd_write"
    (func $fd_write (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_renumber"
    (func $fd_renumber (param i32 i32) (result i32)))
  (memory (export "memory") 1)
  (data (i32.const 16) "x\n")
  (data (i32.const 32) "e\n")
  (func (export "_start")
    (drop (call $fd_renumber (i32.const 1) (i32.const 3)))
    (i32.store (i32.const 0) (i32.const 16))
    (i32.store (i32.const 4) (i32.const 2))
    (drop (call $fd_write (i32.const 3) (i32.const 0) (i32.const 1)
                          (i32.const 8)))
    (drop (call $fd_renumber (i32.const 2) (i32.const 3)))
    (i32.store (i32.const 0) (i32.const 32))
    (drop (call $fd_write (i32.const 3) (i32.const 0) (i32.const 1)
                          (i32.const 8)))))
