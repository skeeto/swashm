;; casts.wat: swashm-wasi --dap's test program for how the listing shows
;; casts, to types with null and without
(module
  (type $p (struct))
  (func $casts (param $x anyref) (result anyref)
    local.get $x
    ref.test (ref $p)
    drop
    local.get $x
    ref.test (ref null $p)
    drop
    local.get $x
    ref.cast (ref null eq)
    drop
    local.get $x
    br_on_cast 0 (ref null any) (ref null $p)
    br_on_cast 0 (ref any) (ref eq)
    drop
    local.get $x
    br_on_cast_fail 0 (ref null any) (ref i31)
    drop
    local.get $x
    ref.cast (ref struct))
  (func $_start (export "_start")
    ref.null any
    call $casts
    drop))
