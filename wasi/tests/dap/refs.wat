;; refs.wat: swashm-wasi --dap's test program for how references look, to
;; functions, structs, i31s and an exception, by types of the module's own
;; numbers, in a start function that calls a WASI function by reference,
;; and the null types' names
(module
  (type $id (func (param f64) (result f32)))
  (type $pt (struct (field i32)))
  ;; To the store these two are 17 and 18, after the WASI functions' types,
  ;; none of which is $id. Here 17 is a struct and 18 a function: whoever
  ;; takes the store's numbers for the module's has both wrong
  (rec (type (func)) (type (func)) (type (func)) (type (func)) (type (func))
       (type (func)) (type (func)) (type (func)) (type (func)) (type (func))
       (type (func)) (type (func)) (type (func)) (type (func)) (type (func))
       (type (struct)) (type (func)))
  (type $yield (func (result i32)))
  (import "wasi_snapshot_preview1" "sched_yield"
    (func $yield (type $yield)))
  (global $g (mut (ref null $id)) (ref.null $id))
  (tag $t (param (ref $id) i31ref (ref $pt)))
  (tag $u)
  (func $f (type $id)
    f32.const 0)
  (func (type $id)
    f32.const 0)
  (func $init
    (local $a (ref null $id)) (local $b funcref) (local $c (ref null $id))
    (local $d (ref null $pt)) (local $e anyref) (local $h i31ref)
    (local $i externref) (local $j externref) (local $k (ref null $yield))
    (local $l exnref)
    ref.func $f
    local.set $a
    ref.func 2
    local.set $b
    ref.func 2
    global.set $g
    i32.const 7
    struct.new $pt
    local.set $d
    local.get $d
    local.set $e
    i32.const -3
    ref.i31
    local.set $h
    local.get $e
    extern.convert_any
    local.set $i
    local.get $h
    extern.convert_any
    local.set $j
    ref.func $yield
    local.tee $k
    call_ref $yield
    drop
    block $caught (result exnref)
      try_table (catch_all_ref $caught)
        throw $u
      end
      unreachable
    end
    local.set $l
    ref.func $f
    i32.const 5
    ref.i31
    local.get $d
    ref.as_non_null
    throw $t)
  (start $init)
  (func (export "_start"))
  (func (param nullref nullfuncref nullexternref nullexnref (ref none))
    block (result nullexternref)
      local.get 2
    end
    drop)
  (elem declare func $f 2 $yield))
