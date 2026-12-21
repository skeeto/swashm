;; values.wat: swashm-wasi --dap's test program for how values look: a
;; local of each kind, stopped at the function breakpoint on $show
(module
  (memory (export "memory") 1)
  (global $pi (mut f64) (f64.const 3.141592653589793))
  (global $big i64 (i64.const -1))

  (func $show (param $a i32) (param $b i64) (param $c f32) (param $d f64)
              (param $e v128) (param $f funcref) (param $g externref)
    nop)

  (func $_start (export "_start")
    i32.const -5
    i64.const 0x123456789
    f32.const 0.1
    f64.const -1e300
    v128.const i32x4 1 2 3 0xffffffff
    ref.func $show
    ref.null extern
    call $show
    f32.const nan
    f64.const inf
    f64.const 1e-7
    f64.const 123456.5
    drop
    drop
    drop
    drop)
  (elem declare func $show))
