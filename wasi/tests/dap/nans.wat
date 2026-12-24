;; nans.wat: swashm-wasi --dap's test program for how NaNs look, as
;; constants, as locals and thrown: canonical, quiet and signaling
(module
  (tag $t (param f32 f64))
  (func $show (param $a f32) (param $b f32) (param $c f64) (param $d f64)
    local.get $b
    local.get $d
    throw $t)
  (func $_start (export "_start")
    f32.const nan
    f32.const -nan:0x200001
    f64.const -nan
    f64.const nan:0xfffffffffffff
    call $show))
