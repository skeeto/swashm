;; sigs.wat: swashm-wasi --dap's test program for long signatures, which
;; the listing cuts short: an import of any type takes a few bytes
(module
  (type $f (func
    (param i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32
           i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32 i32)
    (result i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64
            i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64 i64)))
  (import "" "" (func (type $f)))
  (func $g (type $f) unreachable)
  (func (export "_start")))
