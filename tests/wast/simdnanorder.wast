;; simdnanorder.wast: which NaN f32x4 and f64x2 add and mul return
;;
;; With two quiet NaN lanes the hardware returns the first (aarch64, x86
;; SSE), so operand order decides the payload. C compilers treat a vector
;; add or multiply as commutative: GCC at -O0 on x86-64 put b first in
;; h_simd.inc's inline forms and simd.cpp's helpers, returning b's NaN
;; where -O2 returned a's. simd.cpp's VFOP pins a first, as numeric.cpp's
;; FOP does for the scalar ops (§7.8, nanorder.wast), so every build and
;; mode returns a's NaN here, lane by lane. A signaling first operand
;; comes back quieted on every host; a quiet first operand with a
;; signaling second is left out, where aarch64 prefers the signaling one.
;; sub runs alongside, which no compiler may reorder. Under --canon every
;; NaN here would be canonical: this script is not for that mode.
;;
;; runner skips: canon
;;
;; This is free and unencumbered software released into the public domain.

(module
  (func (export "f32x4.add") (param v128 v128) (result v128)
    (f32x4.add (local.get 0) (local.get 1)))
  (func (export "f32x4.sub") (param v128 v128) (result v128)
    (f32x4.sub (local.get 0) (local.get 1)))
  (func (export "f32x4.mul") (param v128 v128) (result v128)
    (f32x4.mul (local.get 0) (local.get 1)))
  (func (export "f64x2.add") (param v128 v128) (result v128)
    (f64x2.add (local.get 0) (local.get 1)))
  (func (export "f64x2.sub") (param v128 v128) (result v128)
    (f64x2.sub (local.get 0) (local.get 1)))
  (func (export "f64x2.mul") (param v128 v128) (result v128)
    (f64x2.mul (local.get 0) (local.get 1)))

  ;; Against a constant on either side
  (func (export "f32x4.add.k") (param v128) (result v128)
    (f32x4.add (local.get 0)
      (v128.const i32x4 0x7fd00001 0x7fd00002 0x7fd00003 0x7fd00004)))
  (func (export "f32x4.add.kl") (param v128) (result v128)
    (f32x4.add
      (v128.const i32x4 0x7fd00001 0x7fd00002 0x7fd00003 0x7fd00004)
      (local.get 0)))
  (func (export "f32x4.mul.k") (param v128) (result v128)
    (f32x4.mul (local.get 0)
      (v128.const i32x4 0x7fd00001 0x7fd00002 0x7fd00003 0x7fd00004)))
  (func (export "f32x4.mul.kl") (param v128) (result v128)
    (f32x4.mul
      (v128.const i32x4 0x7fd00001 0x7fd00002 0x7fd00003 0x7fd00004)
      (local.get 0)))
  (func (export "f64x2.add.k") (param v128) (result v128)
    (f64x2.add (local.get 0)
      (v128.const i64x2 0x7ffc000000000001 0x7ffc000000000002)))
  (func (export "f64x2.mul.kl") (param v128) (result v128)
    (f64x2.mul
      (v128.const i64x2 0x7ffc000000000001 0x7ffc000000000002)
      (local.get 0)))
)

;; Two quiet NaNs: a's, never b's
(assert_return (invoke "f32x4.add"
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004) (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
(assert_return (invoke "f32x4.add"
  (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004) (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
  (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
(assert_return (invoke "f64x2.add"
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012) (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
(assert_return (invoke "f64x2.add"
  (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002) (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
  (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
(assert_return (invoke "f32x4.sub"
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004) (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
(assert_return (invoke "f32x4.sub"
  (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004) (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
  (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
(assert_return (invoke "f64x2.sub"
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012) (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
(assert_return (invoke "f64x2.sub"
  (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002) (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
  (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
(assert_return (invoke "f32x4.mul"
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004) (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
(assert_return (invoke "f32x4.mul"
  (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004) (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
  (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
(assert_return (invoke "f64x2.mul"
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012) (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
(assert_return (invoke "f64x2.mul"
  (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002) (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
  (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))

;; A signaling first operand, quieted, against a quiet one
(assert_return (invoke "f32x4.add"
  (v128.const i32x4 0x7fa00001 0xffa00002 0x7f800003 0x7f800004) (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
  (v128.const i32x4 0x7fe00001 0xffe00002 0x7fc00003 0x7fc00004))
(assert_return (invoke "f64x2.add"
  (v128.const i64x2 0x7ff0000000000011 0xfff4000000000012) (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
  (v128.const i64x2 0x7ff8000000000011 0xfffc000000000012))
(assert_return (invoke "f32x4.sub"
  (v128.const i32x4 0x7fa00001 0xffa00002 0x7f800003 0x7f800004) (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
  (v128.const i32x4 0x7fe00001 0xffe00002 0x7fc00003 0x7fc00004))
(assert_return (invoke "f64x2.sub"
  (v128.const i64x2 0x7ff0000000000011 0xfff4000000000012) (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
  (v128.const i64x2 0x7ff8000000000011 0xfffc000000000012))
(assert_return (invoke "f32x4.mul"
  (v128.const i32x4 0x7fa00001 0xffa00002 0x7f800003 0x7f800004) (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
  (v128.const i32x4 0x7fe00001 0xffe00002 0x7fc00003 0x7fc00004))
(assert_return (invoke "f64x2.mul"
  (v128.const i64x2 0x7ff0000000000011 0xfff4000000000012) (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
  (v128.const i64x2 0x7ff8000000000011 0xfffc000000000012))

;; One NaN operand: its payload, on either side
(assert_return (invoke "f32x4.add"
  (v128.const i32x4 0x3f800000 0x3f800000 0x3f800000 0x3f800000) (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
  (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
(assert_return (invoke "f32x4.add"
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004) (v128.const i32x4 0x3f800000 0x3f800000 0x3f800000 0x3f800000))
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
(assert_return (invoke "f64x2.add"
  (v128.const i64x2 0x3ff0000000000000 0x3ff0000000000000) (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
  (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
(assert_return (invoke "f64x2.add"
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012) (v128.const i64x2 0x3ff0000000000000 0x3ff0000000000000))
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
(assert_return (invoke "f32x4.mul"
  (v128.const i32x4 0x3f800000 0x3f800000 0x3f800000 0x3f800000) (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
  (v128.const i32x4 0x7fd00001 0xffd00002 0x7fd00003 0x7fd00004))
(assert_return (invoke "f32x4.mul"
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004) (v128.const i32x4 0x3f800000 0x3f800000 0x3f800000 0x3f800000))
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
(assert_return (invoke "f64x2.mul"
  (v128.const i64x2 0x3ff0000000000000 0x3ff0000000000000) (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
  (v128.const i64x2 0x7ffc000000000001 0xfffc000000000002))
(assert_return (invoke "f64x2.mul"
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012) (v128.const i64x2 0x3ff0000000000000 0x3ff0000000000000))
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))

;; Constants: the K operand stays where the source put it
(assert_return (invoke "f32x4.add.k"
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
(assert_return (invoke "f32x4.add.kl"
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
  (v128.const i32x4 0x7fd00001 0x7fd00002 0x7fd00003 0x7fd00004))
(assert_return (invoke "f32x4.mul.k"
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
(assert_return (invoke "f32x4.mul.kl"
  (v128.const i32x4 0x7fe00001 0x7fe00002 0xffe00003 0x7fe00004))
  (v128.const i32x4 0x7fd00001 0x7fd00002 0x7fd00003 0x7fd00004))
(assert_return (invoke "f64x2.add.k"
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
(assert_return (invoke "f64x2.mul.kl"
  (v128.const i64x2 0x7ff8000000000011 0xfff8000000000012))
  (v128.const i64x2 0x7ffc000000000001 0x7ffc000000000002))
