;; relaxedcanon.wast: relaxed SIMD under SWASHM_LOAD_CANONNAN (§7.8, §11.5)
;;
;; runner: --level 3.0 --canon
;;
;; Under --canon, madd and nmadd canonicalize like add, and relaxed min
;; and max are min and max, so every NaN they make is the positive
;; canonical NaN, checked here bit for bit: a payload that the add rule
;; would propagate, nmadd's negated a, 0 * inf (the default NaN, negative
;; on x86), inf - inf, and a NaN c. Lanes that are not NaN pass through,
;; unfused as always. The dot products have no floats.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (func (export "madd32") (param v128 v128 v128) (result v128)
    (f32x4.relaxed_madd (local.get 0) (local.get 1) (local.get 2)))
  (func (export "nmadd32") (param v128 v128 v128) (result v128)
    (f32x4.relaxed_nmadd (local.get 0) (local.get 1) (local.get 2)))
  (func (export "madd64") (param v128 v128 v128) (result v128)
    (f64x2.relaxed_madd (local.get 0) (local.get 1) (local.get 2)))
  (func (export "nmadd64") (param v128 v128 v128) (result v128)
    (f64x2.relaxed_nmadd (local.get 0) (local.get 1) (local.get 2)))
  (func (export "min32") (param v128 v128) (result v128)
    (f32x4.relaxed_min (local.get 0) (local.get 1)))
  (func (export "max32") (param v128 v128) (result v128)
    (f32x4.relaxed_max (local.get 0) (local.get 1)))
  (func (export "min64") (param v128 v128) (result v128)
    (f64x2.relaxed_min (local.get 0) (local.get 1)))
  (func (export "max64") (param v128 v128) (result v128)
    (f64x2.relaxed_max (local.get 0) (local.get 1)))
)

(assert_return
  (invoke "madd32"
    (v128.const i32x4 0x7fe00001 0 0x7f800000 0x3f800400)
    (v128.const i32x4 0x3f800000 0x7f800000 0x3f800000 0x3f7ff800)
    (v128.const i32x4 0x3f800000 0x3f800000 0xff800000 0xbf800000))
  (v128.const i32x4 0x7fc00000 0x7fc00000 0x7fc00000 0))
(assert_return
  (invoke "nmadd32"
    (v128.const i32x4 0x7fe00001 0x3f800000 0xff800000 0x40000000)
    (v128.const i32x4 0x3f800000 0x3f800000 0x3f800000 0x40400000)
    (v128.const i32x4 0x3f800000 0xffd00002 0xff800000 0x40800000))
  (v128.const i32x4 0x7fc00000 0x7fc00000 0x7fc00000 0xc0000000))
(assert_return
  (invoke "madd64"
    (v128.const i64x2 0x7ff4000000000001 0x3ff0000000400000)
    (v128.const i64x2 0x3ff0000000000000 0x3fefffffff800000)
    (v128.const i64x2 0x3ff0000000000000 0xbff0000000000000))
  (v128.const i64x2 0x7ff8000000000000 0))
(assert_return
  (invoke "nmadd64"
    (v128.const i64x2 0x7ff8000000000011 0)
    (v128.const i64x2 0x3ff0000000000000 0xfff0000000000000)
    (v128.const i64x2 0x3ff0000000000000 0x3ff0000000000000))
  (v128.const i64x2 0x7ff8000000000000 0x7ff8000000000000))
(assert_return
  (invoke "min32"
    (v128.const i32x4 0xffc00001 0x3f800000 0x7fa00000 0x80000000)
    (v128.const i32x4 0x3f800000 0x7fc00005 0x3f800000 0))
  (v128.const i32x4 0x7fc00000 0x7fc00000 0x7fc00000 0x80000000))
(assert_return
  (invoke "max32"
    (v128.const i32x4 0xffc00001 0x3f800000 0x7fa00000 0x80000000)
    (v128.const i32x4 0x3f800000 0x7fc00005 0x3f800000 0))
  (v128.const i32x4 0x7fc00000 0x7fc00000 0x7fc00000 0))
(assert_return
  (invoke "min64"
    (v128.const i64x2 0xfff8000000000001 0x8000000000000000)
    (v128.const i64x2 0x3ff0000000000000 0))
  (v128.const i64x2 0x7ff8000000000000 0x8000000000000000))
(assert_return
  (invoke "max64"
    (v128.const i64x2 0x3ff0000000000000 0x8000000000000000)
    (v128.const i64x2 0x7ff0000000000001 0))
  (v128.const i64x2 0x7ff8000000000000 0))
