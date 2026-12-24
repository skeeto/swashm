;; swashm-run-start.wat: a start function that prints, for the swashm-run
;; CTests (tools/)
;; This is free and unencumbered software released into the public domain.
(module
  (import "host" "print" (func $print (param i32 i32)))
  (memory 1)
  (data (i32.const 0) "started\n")
  (func $start
    i32.const 0
    i32.const 8
    call $print)
  (func (export "id") (param i32) (result i32)
    local.get 0)
  (start $start)
)
