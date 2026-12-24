;; deep.wat: swashm-wasi --dap's test program for a deep stack: a function
;; that calls itself, counting, until the stack runs out
(module
  (func $down (param $n i32)
    local.get $n
    i32.const 1
    i32.add
    call $down)
  (func $_start (export "_start")
    i32.const 0
    call $down))
