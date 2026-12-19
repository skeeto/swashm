;; trap.wat: a trap two calls deep, for the backtrace
(module
  (memory (export "memory") 1)
  (func $inner (param i32) (result i32)
    (i32.div_u (i32.const 1) (local.get 0)))
  (func $outer (result i32) (call $inner (i32.const 0)))
  (func (export "_start") (drop (call $outer))))
