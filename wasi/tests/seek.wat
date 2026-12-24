;; seek.wat: fd_readdir from cookies in no order, on descriptor 3
;;
;; Exits with 1 if a call fails, and with 2 if an entry's next cookie isn't
;; one more than its own. A cookie past the end has no entry. wasi-unit
;; runs this on more entries, for the fuel it takes.
(module
  (import "wasi_snapshot_preview1" "fd_readdir"
    (func $readdir (param i32 i32 i32 i64 i32) (result i32)))
  (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32)))
  (memory (export "memory") 1)

  ;; One entry's header at 16, and at 0 how much came
  (func $seek (param $cookie i64)
    (if (call $readdir (i32.const 3) (i32.const 16) (i32.const 24)
                       (local.get $cookie) (i32.const 0))
      (then (call $exit (i32.const 1))))
    (if (i32.load (i32.const 0))
      (then
        (if (i64.ne (i64.load (i32.const 16))
                    (i64.add (local.get $cookie) (i64.const 1)))
          (then (call $exit (i32.const 2)))))))

  (func (export "_start")
    (call $seek (i64.const 900))
    (call $seek (i64.const 3))
    (call $seek (i64.const 500))
    (call $seek (i64.const 500))
    (call $seek (i64.const 499))
    (call $seek (i64.const 1000000))
    (call $seek (i64.const 2))
    (call $seek (i64.const 0))
    (call $seek (i64.const 4))))
