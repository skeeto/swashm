;; ops.wat: swashm-wasi --dap's test program for the listing: each kind of
;; immediate, in code that never runs, and floats that need their bits
(module
  (type $f (func (param i32) (result i64 f32)))
  (type $s (struct (field i32) (field (mut i64))))
  (type $a (array (mut i8)))
  (memory 1)
  (memory 1)
  (table 1 funcref)
  (table 1 externref)
  (global (mut v128) (v128.const i64x2 0 0))
  (tag (param i32))
  (data "")
  (elem func $g)
  (func $g (type $f) unreachable)
  (func $_start (export "_start"))
  (func $ops (local $x (ref null $s))
    block (result i32 i64) unreachable end
    loop (result v128) unreachable end
    unreachable
    if (result (ref null $s)) unreachable else unreachable end
    block (result i32)
      try_table (result (ref struct)) (catch 0 0) (catch_all 1)
        unreachable
      end
      unreachable
    end
    block (result exnref)
      try_table (catch_all_ref 0)
      end
      unreachable
    end
    unreachable
    br_table 0 0 0
    select (result exnref)
    unreachable
    global.set 0
    ref.null extern
    table.set 1
    table.copy 0 0
    i32.load
    i32.load 1 offset=4 align=1
    unreachable
    v128.load64_lane 1 offset=16 1
    i16x8.extract_lane_u 7
    unreachable
    i8x16.shuffle 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 31
    v128.const i32x4 1 2 3 0xffffffff
    i64.const -9223372036854775808
    unreachable
    call_ref $f
    unreachable
    return_call $_start)
  (func $more (result f64)
    unreachable
    memory.copy 1 0
    memory.fill 1
    data.drop 0
    elem.drop 0
    struct.set $s 1
    array.new_fixed $a 2
    unreachable
    array.new_data $a 0
    unreachable
    array.copy $a $a
    br_on_null 0
    unreachable
    throw 0
    f32.const 0.1
    f32.const 3.4028235e38
    f64.const 0.1
    f64.const -1e22
    f64.const 0.30000000000000004
    f64.const 0x1.fffffffffffffp+1023
    f64.const 5e-324
    unreachable))
