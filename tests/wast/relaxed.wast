;; relaxed.wast: relaxed SIMD's deterministic choices (§11.5)
;;
;; runner: --level 3.0
;;
;; madd and nmadd are unfused, round(round(a*b) + c), on every host and
;; compiler: each input here is chosen so that a fused multiply-add gives
;; another result. x*y = 1 - 2^-26 rounds to 1 in f32 (1 - 2^-60 in
;; f64), so x*y - 1 is 0 unfused and -2^-26 fused; max*2 overflows to
;; inf, where fused max*2 - max is max; and one case from the newer
;; testsuite catches an f32 result rounded from the exact f64 sum. The
;; operands arrive as parameters, constants and locals, and the result
;; overwrites an operand's local, so every translation path is covered.
;; The dot products take a and b signed, as the reference interpreter
;; does (§11.5, §16 question 1): i16 pair sums wrap, and the add form
;; sums its four products exactly. The corners where b's top bit is set,
;; -128 * -128 twice, and the newer testsuite's, each with the reference
;; interpreter's result, one of those its "either" lists. The other
;; relaxed ops run 2.0's handlers, one case each.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (func (export "f32x4.relaxed_madd") (param v128 v128 v128) (result v128)
    (f32x4.relaxed_madd (local.get 0) (local.get 1) (local.get 2)))
  (func (export "f32x4.relaxed_nmadd") (param v128 v128 v128) (result v128)
    (f32x4.relaxed_nmadd (local.get 0) (local.get 1) (local.get 2)))
  (func (export "f64x2.relaxed_madd") (param v128 v128 v128) (result v128)
    (f64x2.relaxed_madd (local.get 0) (local.get 1) (local.get 2)))
  (func (export "f64x2.relaxed_nmadd") (param v128 v128 v128) (result v128)
    (f64x2.relaxed_nmadd (local.get 0) (local.get 1) (local.get 2)))

  ;; x*y - 1 with constant operands, each in turn
  (func (export "madd32-const") (result v128)
    (f32x4.relaxed_madd
      (v128.const i32x4 0x3f800400 0x3f800400 0x3f800400 0x3f800400)
      (v128.const i32x4 0x3f7ff800 0x3f7ff800 0x3f7ff800 0x3f7ff800)
      (v128.const f32x4 -1 -1 -1 -1)))
  (func (export "madd64-const") (param v128) (result v128)
    (f64x2.relaxed_madd
      (local.get 0)
      (v128.const i64x2 0x3fefffffff800000 0x3fefffffff800000)
      (v128.const f64x2 -1 -1)))

  ;; In place: each result over an operand's local, a constant operand
  (func (export "madd32-inplace") (param v128 v128 v128) (result v128)
    (local.set 0 (f32x4.relaxed_madd (local.get 0) (local.get 1) (local.get 2)))
    (local.set 1 (f32x4.relaxed_nmadd (local.get 1) (local.get 1)
                                      (v128.const f32x4 1 1 1 1)))
    (f32x4.relaxed_madd (local.get 1) (v128.const f32x4 1 1 1 1) (local.get 0)))
  ;; One madd's result as the next one's a
  (func (export "madd64-chain") (param v128 v128 v128) (result v128)
    (f64x2.relaxed_madd
      (f64x2.relaxed_madd (local.get 0) (local.get 1) (local.get 2))
      (v128.const f64x2 0x1p60 0x1p60)
      (v128.const f64x2 1 1)))

  (func (export "i16x8.relaxed_dot_i8x16_i7x16_s") (param v128 v128) (result v128)
    (i16x8.relaxed_dot_i8x16_i7x16_s (local.get 0) (local.get 1)))
  (func (export "i32x4.relaxed_dot_i8x16_i7x16_add_s")
        (param v128 v128 v128) (result v128)
    (i32x4.relaxed_dot_i8x16_i7x16_add_s (local.get 0) (local.get 1) (local.get 2)))

  (func (export "swizzle") (param v128 v128) (result v128)
    (i8x16.relaxed_swizzle (local.get 0) (local.get 1)))
  (func (export "trunc_f32x4_s") (param v128) (result v128)
    (i32x4.relaxed_trunc_f32x4_s (local.get 0)))
  (func (export "trunc_f32x4_u") (param v128) (result v128)
    (i32x4.relaxed_trunc_f32x4_u (local.get 0)))
  (func (export "trunc_f64x2_s_zero") (param v128) (result v128)
    (i32x4.relaxed_trunc_f64x2_s_zero (local.get 0)))
  (func (export "trunc_f64x2_u_zero") (param v128) (result v128)
    (i32x4.relaxed_trunc_f64x2_u_zero (local.get 0)))
  (func (export "laneselect8") (param v128 v128 v128) (result v128)
    (i8x16.relaxed_laneselect (local.get 0) (local.get 1) (local.get 2)))
  (func (export "laneselect64") (param v128 v128 v128) (result v128)
    (i64x2.relaxed_laneselect (local.get 0) (local.get 1) (local.get 2)))
  (func (export "min32") (param v128 v128) (result v128)
    (f32x4.relaxed_min (local.get 0) (local.get 1)))
  (func (export "max64") (param v128 v128) (result v128)
    (f64x2.relaxed_max (local.get 0) (local.get 1)))
  (func (export "q15mulr") (param v128 v128) (result v128)
    (i16x8.relaxed_q15mulr_s (local.get 0) (local.get 1)))
)

;; Unfused, lane by lane: x*y - 1; max*2 - max; the double rounding
;; case; 2*3 + 4
(assert_return
  (invoke "f32x4.relaxed_madd"
    (v128.const i32x4 0x3f800400 0x7f7fffff 0x3ff40a3e 0x40000000)
    (v128.const i32x4 0x3f7ff800 0x40000000 0x3fe158e1 0x40400000)
    (v128.const i32x4 0xbf800000 0xff7fffff 0xafa0fbff 0x40800000))
  (v128.const i32x4 0x00000000 0x7f800000 0x4056d1bb 0x41200000))
(assert_return
  (invoke "f32x4.relaxed_nmadd"
    (v128.const i32x4 0x3f800400 0x7f7fffff 0x3f800400 0x40000000)
    (v128.const i32x4 0x3f7ff800 0x40000000 0x3f7ff800 0x40400000)
    (v128.const i32x4 0x3f800000 0x7f7fffff 0xbf800000 0x40800000))
  (v128.const i32x4 0x00000000 0xff800000 0xc0000000 0xc0000000))
(assert_return
  (invoke "f64x2.relaxed_madd"
    (v128.const i64x2 0x3ff0000000400000 0x7fefffffffffffff)
    (v128.const i64x2 0x3fefffffff800000 0x4000000000000000)
    (v128.const i64x2 0xbff0000000000000 0xffefffffffffffff))
  (v128.const i64x2 0 0x7ff0000000000000))
(assert_return
  (invoke "f64x2.relaxed_nmadd"
    (v128.const i64x2 0x3ff0000000400000 0x7fefffffffffffff)
    (v128.const i64x2 0x3fefffffff800000 0x4000000000000000)
    (v128.const i64x2 0x3ff0000000000000 0x7fefffffffffffff))
  (v128.const i64x2 0 0xfff0000000000000))
(assert_return (invoke "madd32-const") (v128.const i32x4 0 0 0 0))
(assert_return
  (invoke "madd64-const" (v128.const i64x2 0x3ff0000000400000 0x3ff0000000400000))
  (v128.const i64x2 0 0))

;; a = x*y - 1 = 0; b = -(y*y) + 1 = 2^-12, as y*y = 1 - 2^-12 + 2^-26
;; rounds to 1 - 2^-12 (fused, 2^-12 - 2^-26); then b*1 + a = 2^-12
(assert_return
  (invoke "madd32-inplace"
    (v128.const i32x4 0x3f800400 0x3f800400 0x3f800400 0x3f800400)
    (v128.const i32x4 0x3f7ff800 0x3f7ff800 0x3f7ff800 0x3f7ff800)
    (v128.const f32x4 -1 -1 -1 -1))
  (v128.const i32x4 0x39800000 0x39800000 0x39800000 0x39800000))
;; (x*y - 1)*2^60 + 1 = 0*2^60 + 1 = 1; fused, -2^-60*2^60 + 1 = 0
(assert_return
  (invoke "madd64-chain"
    (v128.const i64x2 0x3ff0000000400000 0x3ff0000000400000)
    (v128.const i64x2 0x3fefffffff800000 0x3fefffffff800000)
    (v128.const f64x2 -1 -1))
  (v128.const f64x2 1 1))

;; NaNs: a non-canonical input NaN, whose payload makes only an
;; arithmetic NaN; then a canonical input NaN, and the infinities'
;; 0 * inf and inf - inf, which must each make a canonical NaN
(assert_return
  (invoke "f32x4.relaxed_madd"
    (v128.const f32x4 nan:0x200000 1 0 inf)
    (v128.const f32x4 1 1 inf 1)
    (v128.const f32x4 1 nan 1 -inf))
  (v128.const f32x4 nan:arithmetic nan:canonical nan:canonical nan:canonical))
(assert_return
  (invoke "f64x2.relaxed_nmadd"
    (v128.const f64x2 0 inf)
    (v128.const f64x2 inf 1)
    (v128.const f64x2 1 inf))
  (v128.const f64x2 nan:canonical nan:canonical))

;; The dot product, a and b signed: -128 * -128 twice is 32768, the one
;; pair sum past i16, which wraps to -32768; 127 * -128 and -128 * 127
;; twice are -32512; b = -127 is -127, not 129; mixed signs, both
;; maxima, and -128 * -1 + -128 * -128. Then the newer testsuite's four
;; corners, its first "either" result (signed, wrapping)
(assert_return
  (invoke "i16x8.relaxed_dot_i8x16_i7x16_s"
    (v128.const i8x16 -128 -128 127 127 -128 -128 -128 127 1 -1 -128 -128 127 127 -128 -128)
    (v128.const i8x16 -128 -128 -128 -128 127 127 -127 -127 -1 1 -127 -127 127 127 -1 -128))
  (v128.const i16x8 -32768 -32512 -32512 127 -2 32512 32258 16512))
(assert_return
  (invoke "i16x8.relaxed_dot_i8x16_i7x16_s"
    (v128.const i8x16 -128 -128 -128 -128 127 127 127 127 -128 -128 -128 -128 127 127 127 127)
    (v128.const i8x16 -128 -128 -127 -127 -128 -128 -1 -1 -128 -128 -127 -127 -128 -128 -1 -1))
  (v128.const i16x8 -32768 32512 -32512 -254 -32768 32512 -32512 -254))
;; The add form: each four products' exact sum (lane 0 is 32768 - 32512
;; + 1, no i16 sum between), plus c, wrapping both ways; the newer
;; testsuite's corners, its third "either" result (signed, 32-bit); and
;; -128 * -128 four times, 65536, plus c at the i32 limits
(assert_return
  (invoke "i32x4.relaxed_dot_i8x16_i7x16_add_s"
    (v128.const i8x16 -128 -128 127 127 -128 -128 -128 127 1 -1 -128 -128 127 127 -128 -128)
    (v128.const i8x16 -128 -128 -128 -128 127 127 -127 -127 -1 1 -127 -127 127 127 -1 -128)
    (v128.const i32x4 1 0x80000000 0x7fffffff -1))
  (v128.const i32x4 0x101 0x7fff817f 0x80007efd 0xbe81))
(assert_return
  (invoke "i32x4.relaxed_dot_i8x16_i7x16_add_s"
    (v128.const i8x16 -128 -128 -128 -128 -128 -128 -128 -128 127 127 127 127 127 127 127 127)
    (v128.const i8x16 -128 -128 -128 -128 -127 -127 -127 -127 -128 -128 -128 -128 -1 -1 -1 -1)
    (v128.const i32x4 1 2 3 4))
  (v128.const i32x4 65537 65026 -65021 -504))
(assert_return
  (invoke "i32x4.relaxed_dot_i8x16_i7x16_add_s"
    (v128.const i8x16 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128)
    (v128.const i8x16 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128 -128)
    (v128.const i32x4 0 0x7fffffff 0x80000000 -65536))
  (v128.const i32x4 65536 0x8000ffff 0x80010000 0))

;; The aliases: 2.0's swizzle, trunc_sat, bitselect, min, max, q15mulr
(assert_return
  (invoke "swizzle"
    (v128.const i8x16 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15)
    (v128.const i8x16 15 16 128 255 0 1 2 3 4 5 6 7 8 9 10 31))
  (v128.const i8x16 15 0 0 0 0 1 2 3 4 5 6 7 8 9 10 0))
(assert_return
  (invoke "trunc_f32x4_s" (v128.const f32x4 nan -inf 3e9 -2.5))
  (v128.const i32x4 0 0x80000000 0x7fffffff -2))
(assert_return
  (invoke "trunc_f32x4_u" (v128.const f32x4 nan -1 5e9 2.5))
  (v128.const i32x4 0 0 0xffffffff 2))
(assert_return
  (invoke "trunc_f64x2_s_zero" (v128.const f64x2 -3e9 nan))
  (v128.const i32x4 0x80000000 0 0 0))
(assert_return
  (invoke "trunc_f64x2_u_zero" (v128.const f64x2 5e9 1.9))
  (v128.const i32x4 0xffffffff 1 0 0))
(assert_return
  (invoke "laneselect8"
    (v128.const i64x2 0x1111111111111111 0x2222222222222222)
    (v128.const i64x2 0x4444444444444444 0x8888888888888888)
    (v128.const i64x2 0x00ff0f0f00000001 0xff00f0f0ffffffff))
  (v128.const i64x2 0x4411414144444445 0x2288282822222222))
(assert_return
  (invoke "laneselect64"
    (v128.const i64x2 -1 0)
    (v128.const i64x2 0 -1)
    (v128.const i64x2 0x8000000000000001 0x7ffffffffffffffe))
  (v128.const i64x2 0x8000000000000001 0x8000000000000001))
(assert_return
  (invoke "min32"
    (v128.const f32x4 0 -0 nan 1)
    (v128.const f32x4 -0 0 1 2))
  (v128.const f32x4 -0 -0 nan:canonical 1))
(assert_return
  (invoke "max64" (v128.const f64x2 0 nan) (v128.const f64x2 -0 1))
  (v128.const f64x2 0 nan:canonical))
(assert_return
  (invoke "q15mulr"
    (v128.const i16x8 -32768 -32768 16384 -16384 1 0 32767 -1)
    (v128.const i16x8 -32768 32767 16384 16384 16384 9 32767 1))
  (v128.const i16x8 32767 -32767 8192 -8192 1 0 32766 0))

;; The opcodes decode under 3.0: those of relaxed SIMD fail validation
;; for want of operands, and the first code past them is still illegal
(assert_invalid
  (module binary  ;; 0xFD 256, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\80\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 257, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\81\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 260, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\84\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 261, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\85\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 264, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\88\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 265, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\89\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 268, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\8c\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 269, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\8d\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 272, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\90\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 273, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\91\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 274, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\92\02\0b")
  "type mismatch")
(assert_invalid
  (module binary  ;; 0xFD 275, no operands
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\93\02\0b")
  "type mismatch")
(assert_malformed
  (module binary  ;; 0xFD 276
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\07\01\05\00\fd\94\02\0b")
  "illegal opcode")
(assert_malformed
  (module binary  ;; 0xFD 32767
    "\00asm" "\01\00\00\00"
    "\01\04\01\60\00\00"            ;; type: [] -> []
    "\03\02\01\00"                  ;; func
    "\0a\08\01\06\00\fd\ff\ff\01\0b")
  "illegal opcode")
