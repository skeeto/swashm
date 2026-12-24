;; widespans.wast: frames with much between their references
;;
;; runner: --level 3.0 --gcyoung 4 --steps 3
;;
;; One entry of a function's map covers what an instruction pushes, from
;; the first reference to the last, and one its parameters. Up to 0.5.0 a
;; collection tested each slot between them, in every frame, for the one
;; unit of fuel that a frame costs: 47 steps a unit with a stack of 1 MiB
;; and 663 with 64. How the slots lie depends on the translation, so fuel
;; can't pay for them. Now they aren't looked at, and an entry is gone
;; when its last reference is. Each allocation here makes a collection
;; that goes through 100 frames, each
;;   - params: with a reference before and one after 50 v128 parameters;
;;   - held: with two results of a call, before and after 50 v128s, twice;
;;   - left: with 50 v128s left of such results, and no reference, twice;
;;   - ones: with an i32 left of (i32 ref i32 ref), 20 times.
;;
;; This is free and unencumbered software released into the public domain.

(module
  (type $s (struct))
  (global $n (mut i32) (i32.const 0))
  (global $ref (mut anyref) (ref.null any))

  (func $collect
    (local $n i32)
    (local.set $n (global.get $n))
    (loop $l
      (drop (struct.new $s))
      (br_if $l (local.tee $n (i32.sub (local.get $n) (i32.const 1))))))

  (type $wide (func (param i32 anyref
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    anyref)))
  (func $params (type $wide)
    (if (i32.eqz (local.get 0))
      (then (call $collect) (return)))
    (call $params (i32.sub (local.get 0) (i32.const 1)) (local.get 1)
      (local.get 2) (local.get 3) (local.get 4) (local.get 5)
      (local.get 6) (local.get 7) (local.get 8) (local.get 9)
      (local.get 10) (local.get 11) (local.get 12) (local.get 13)
      (local.get 14) (local.get 15) (local.get 16) (local.get 17)
      (local.get 18) (local.get 19) (local.get 20) (local.get 21)
      (local.get 22) (local.get 23) (local.get 24) (local.get 25)
      (local.get 26) (local.get 27) (local.get 28) (local.get 29)
      (local.get 30) (local.get 31) (local.get 32) (local.get 33)
      (local.get 34) (local.get 35) (local.get 36) (local.get 37)
      (local.get 38) (local.get 39) (local.get 40) (local.get 41)
      (local.get 42) (local.get 43) (local.get 44) (local.get 45)
      (local.get 46) (local.get 47) (local.get 48) (local.get 49)
      (local.get 50) (local.get 51) (local.get 52)))
  (func (export "params") (param $d i32) (param $n i32) (local $v v128)
    (global.set $n (local.get $n))
    (call $params (local.get $d) (global.get $ref)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v) (local.get $v) (local.get $v)
      (local.get $v) (local.get $v)
      (global.get $ref)))

  (func $two (result anyref
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    anyref) (local $v v128)
    (global.get $ref)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v)
    (global.get $ref))
  (func $held (param $d i32)
    (call $two) (call $two)
    (if (local.get $d)
      (then (call $held (i32.sub (local.get $d) (i32.const 1))))
      (else (call $collect)))
    (return))
  (func (export "held") (param $d i32) (param $n i32)
    (global.set $n (local.get $n))
    (call $held (local.get $d)))

  (func $after (result
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    v128 v128 v128 v128 v128 v128 v128 v128 v128 v128 v128
    anyref i32 anyref) (local $v v128)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v) (local.get $v) (local.get $v)
    (local.get $v) (local.get $v)
    (global.get $ref) (i32.const 0) (global.get $ref))
  (func $left (param $d i32)
    (call $after) (drop) (drop) (drop)
    (call $after) (drop) (drop) (drop)
    (if (local.get $d)
      (then (call $left (i32.sub (local.get $d) (i32.const 1))))
      (else (call $collect)))
    (return))
  (func (export "left") (param $d i32) (param $n i32)
    (global.set $n (local.get $n))
    (call $left (local.get $d)))

  (func $four (result i32 anyref i32 anyref)
    (i32.const 0) (global.get $ref) (i32.const 0) (global.get $ref))
  (func $ones (param $d i32)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (call $four) (drop) (drop) (drop) (call $four) (drop) (drop) (drop)
    (if (local.get $d)
      (then (call $ones (i32.sub (local.get $d) (i32.const 1))))
      (else (call $collect)))
    (return))
  (func (export "ones") (param $d i32) (param $n i32)
    (global.set $n (local.get $n))
    (call $ones (local.get $d)))

  (func (export "refs")
    (global.set $ref (struct.new $s)))
)

(assert_return (invoke "params" (i32.const 100) (i32.const 100)))
(assert_return (invoke "held" (i32.const 100) (i32.const 100)))
(assert_return (invoke "left" (i32.const 100) (i32.const 100)))
(assert_return (invoke "ones" (i32.const 100) (i32.const 100)))

;; The same with references to an object
(assert_return (invoke "refs"))
(assert_return (invoke "params" (i32.const 100) (i32.const 100)))
(assert_return (invoke "held" (i32.const 100) (i32.const 100)))
(assert_return (invoke "left" (i32.const 100) (i32.const 100)))
(assert_return (invoke "ones" (i32.const 100) (i32.const 100)))
