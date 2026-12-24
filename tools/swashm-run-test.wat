;; swashm-run-test.wat: the module the swashm-run CTests run (tools/)
;; This is free and unencumbered software released into the public domain.
(module
  (import "host" "print" (func $print (param i32 i32)))
  (import "host" "print_i64" (func $printi64 (param i64)))
  (import "host" "fuel" (func $fuel (result i64)))
  (import "host" "trap" (func $trap (param i32 i32)))
  (memory (export "mem") 1)
  (data (i32.const 16) "hello, world\n")
  (data (i32.const 32) "boom")
  (data (i32.const 48) "a\1b[2J\n  #0 func 0 \"b\"")
  (func $add (export "add") (param i32 i32) (result i32)
    local.get 0
    local.get 1
    i32.add)
  (func $hello (export "hello")
    i32.const 16
    i32.const 13
    call $print)
  (func $spin (export "spin")
    loop
      br 0
    end)
  (func $div (export "div") (param i32 i32) (result i32)
    local.get 0
    local.get 1
    i32.div_s)
  (func $callsdiv (export "callsdiv") (param i32) (result i32)
    i32.const 1
    local.get 0
    call $div)
  (func $boom (export "boom")
    i32.const 32
    i32.const 4
    call $trap)
  (func $swap (export "swap") (param f32 f64) (result f64 f32)
    local.get 1
    local.get 0)
  (func $grow (export "grow") (result i32)
    i32.const 1
    memory.grow)
  (func $id128 (export "id128") (param v128) (result v128)
    local.get 0)
  (func $getfuel (export "fuel") (result i64)
    call $fuel
    call $printi64
    call $fuel)
  (func $forge (export "forge")
    i32.const 48
    i32.const 21
    call $trap)
)
