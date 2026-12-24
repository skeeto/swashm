;; paths.wat: make a symlink, move it and remove it, all in descriptor 3,
;; by short names and by a path of 2,000 bytes, as its target is long too
;;
;; Any error is a trap. A call that runs out of fuel begins anew, so if it
;; had changed something before that, it would fail. wasi-unit has it run
;; out in every place.
(module
  (import "wasi_snapshot_preview1" "path_symlink"
    (func $symlink (param i32 i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "path_rename"
    (func $rename (param i32 i32 i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "path_unlink_file"
    (func $unlink (param i32 i32 i32) (result i32)))
  (memory (export "memory") 1)
  (data (i32.const 0) "s")

  (func $check (param $errno i32)
    (if (local.get $errno) (then (unreachable))))

  (func (export "_start")
    ;; "xxx...x" at 2000, and ".///...///t" at 4000
    (memory.fill (i32.const 2000) (i32.const 0x78) (i32.const 2000))
    (memory.fill (i32.const 4000) (i32.const 0x2f) (i32.const 2000))
    (i32.store8 (i32.const 4000) (i32.const 0x2e))
    (i32.store8 (i32.const 5999) (i32.const 0x74))
    (call $check (call $symlink (i32.const 2000) (i32.const 2000)
                                (i32.const 3) (i32.const 0) (i32.const 1)))
    (call $check (call $rename (i32.const 3) (i32.const 0) (i32.const 1)
                               (i32.const 3) (i32.const 4000)
                               (i32.const 2000)))
    (call $check (call $unlink (i32.const 3) (i32.const 4000)
                               (i32.const 2000)))))
