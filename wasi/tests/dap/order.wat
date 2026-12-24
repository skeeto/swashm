;; order.wat: swashm-wasi --dap's test program for instructions whose
;; operands the binary has in another order than the text format
(module
  (type $v (func))
  (type $i (func (result i32)))
  (memory 1)
  (memory 1)
  (table 1 funcref)
  (table 1 funcref)
  (data "zero")
  (data "one")
  (data "two")
  (elem func)
  (elem func)
  (elem func)
  (func $_start (export "_start")
    i32.const 0
    i32.const 0
    i32.const 3
    memory.init 1 2
    i32.const 0
    i32.const 0
    i32.const 0
    table.init 1 2
    i32.const 0
    call_indirect 1 (type $i)
    drop
    i32.const 0
    return_call_indirect 1 (type $v)))
