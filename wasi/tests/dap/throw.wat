;; throw.wat: swashm-wasi --dap's test program for exceptions: one thrown
;; and caught, then one thrown that nothing catches
(module
  (memory (export "memory") 1)
  (tag $oops (param i32))

  (func $thrower (param $code i32)
    local.get $code
    throw $oops)

  (func $catcher (result i32)
    block $handler (result i32)
      try_table (catch $oops $handler)
        i32.const 7
        call $thrower
      end
      i32.const 0
    end)

  (func $_start (export "_start")
    call $catcher
    call $thrower))
